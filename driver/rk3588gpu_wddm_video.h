// rk3588gpu_wddm_video.h：第 2 段 WDDM 共享契约头的视频段：Escape 0xE07、0xE08、0xE0A～0xE0C、0xE11 的入参与出参布局与视频私有数据。
// 文档：VID-ENG-SFMT、VID-PLAT-DIAG、KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头是 rk3588gpu_wddm.h 的子头，只经它包含：伞头在末尾、extern "C" 之内包含本头，各方仍只包含伞头。
// 本头用到伞头的定宽整数、RKGPU_W_STATIC_ASSERT / RKGPU_W_OFFSETOF、§7～§18 的 magic（§21 的 magic 互不相等断言）；节号沿用伞头。
#pragma once
#if !defined(RKGPU_WDDM_H_INSIDE)
#  error "rk3588gpu_wddm_video.h is included only through rk3588gpu_wddm.h"
#endif

// =====================================================================================================================
// 16d. 视频平台诊断追加：Escape 0xE07 VIDEO_PROBE 的入参与输出布局（按需为 vdec0、vdec1、AV1、编码核、VDPU121、
//      rkjpegd、VEPU121、RGA3 或 IEP2 上电、读快照、下电）。权限管理级 + Level 2（与 0x814/0xE04/0xE05 同一套属性）。单元 0 = vdec0：模式 0 上电后立即下电，不访问
//      vdec0 的寄存器；模式 1 在上电与下电之间读产品号与两组 IOMMU 的寄存器（HwId 与 Mmu 两块为它准备，没执行
//      到的填 0）；模式 2 在模式 1 之前加软复位与经复位线的硬复位，并把两组 IOMMU 的分页打开与关闭（HwId 是复位
//      之后的读数，Mmu 是打开分页之后的读数）。单元 2 = AV1（VDPU981）与它的 VSI IOMMU：模式 0 先执行 vdec0 的
//      上电序列再执行 AV1 的，随即反序下电，不访问 AV1 的寄存器；模式 1 在 AV1 上电之后读 swreg0、swreg1 与
//      VSI 的 0x384、0x388、0x380（只读 Linux 在同一状态下读过的寄存器），HwId 收 swreg0、Mmu[0][0..2] 收
//      VSI 的 0x388、0x384、0x380（Mmu 的其余 7 个字为 0）；模式 2 先执行 AV1 的复位与 VSI 分页的关闭再打开，
//      再读寄存器、关闭 VSI 分页、下电。版本 2 起出参末尾另平铺三行 AV1 快照（SnapAv1），单元 0 的探测不执行
//      AV1 的序列，这三行全 0。
//      单元 1 = vdec1（VDPU381，第二个解码核）与它的两组 IOMMU（窗口 0xFDC48000，布局与 vdec0 相同）：探测经
//      VDPU 公共段的取放（RkgVidVdpuGet / RkgVidVdpuPut）上电，不夹在 vdec0 的上下电之间。模式 0 取公共段 → vdec1
//      上电表 → 立即下电 → 放公共段，不访问 vdec1 的窗口；模式 1 在上电与下电之间做"能否访问 vdec1"判定，读
//      vdec0 探测模式 1 读的同一组寄存器（换 vdec1 的窗口），HwId 收产品号、Mmu[g][0..1] 收组 g 的 DTE_ADDR 与
//      STATUS（其余 6 格为 0）；模式 2 在判定与读数之间加两段——软复位、用设备级空页目录打开两组分页，读数之后
//      关闭两组分页再下电。SnapVdec1 的三行（版本 4）是 vdec1 快照（PMU 9 个、vdec1 的 CRU 4 个、GPLL 4 个）：
//      上电前、上电后、下电后；视频单元任一在运行时按 STATUS_DEVICE_BUSY 拒绝。
//      单元 3 = 编码核 0（VEPU580）与它的两组 IOMMU，单元 4 = 编码核 1：模式 0 只执行上电表、随即反序下电（单元 3
//      是核 0，单元 4 是核 0 再核 1，下电先核 1 再核 0），不访问编码窗口；模式 1 在"能否访问编码核 0/1"判定通过
//      之后读编码核的 0x000、0x02C 与两组 IOMMU 的 DTE_ADDR、STATUS（只读厂商驱动在同一状态下读过的寄存器），
//      HwId 收 0x000，Mmu[g][0]、Mmu[g][1] 收组 g 的 DTE_ADDR 与 STATUS（其余 6 格为 0）；模式 2 先做编码核的
//      软复位、用设备级空页目录打开该核的两组分页，读数之后关闭两组分页再下电。版本 3 在末尾追加编码的 CRU 三行
//      （SnapVenc，单元 3、4 填），已有字段的偏移逐个不变。
//      单元 5 = VDPU121（旧格式解码）与它的一组 IOMMU：探测经 VDPU 公共段与低速段的取放上电（RkgVidVdpuGet /
//      RkgVidVdpuLowGet），不夹在 vdec0 的上下电之间。模式 0 取两段 → VDPU121 上电表 → 立即下电 → 放两段，不访问
//      窗口；模式 1 在上下电之间读 0x4DC、0x4E8、0x500、强制复位之前的 IOMMU 四个寄存器与 0xC10（读 0xC10 之前写
//      一行 D 并落盘）；模式 2 先读通路核对表，再强制复位并打开一组分页（记下强制复位的长轮询读次数），读打开分页
//      之后的 IOMMU 四个寄存器、软复位前后的 DTE_ADDR 与软复位的 10 次读，关闭分页再下电。版本 5 在末尾追加
//      VDPU121 段的 43 个字（版本号在 vdec1 的 4 之上加 1，避开单元 1 已占用的版本）。
//      单元 6 = rkjpegd（JPEG 解码）与它的一组 IOMMU（窗口 0xFDB90000，长 0x500，IOMMU 组在 +0x480）：探测经 VDPU
//      公共段的取放上电（RkgVidVdpuGet / RkgVidVdpuPut），不夹在 vdec0 的上下电之间。模式 0 取公共段 → rkjpegd
//      上电表 → 立即下电 → 放公共段，不访问窗口；模式 1 在上下电之间读 0x000、0x004、0x09C 与强制复位之前的
//      IOMMU 四个寄存器（第一笔读之前写一行 D 并落盘）；模式 2 先读 0x000 做通路核对，再强制复位并打开一组分页
//      （记下强制复位的长轮询读次数），读打开分页之后的 IOMMU 四个寄存器、逐笔做软复位并在之后每 1 µs 读一次
//      0x004 共 10 次、读软复位前后的 DTE_ADDR 与软复位之后的 STATUS，关闭分页再下电。版本 6 在末尾追加 rkjpegd
//      段的 43 个字（版本号在 VDPU121 的 5 之上加 1）。
//      单元 8 = RGA3 的两个核（窗口 0xFDB60000 与 0xFDB70000，各 0x1000，IOMMU 在本核块内 +0xF00）：探测按
//      Parameters\VideoRgaCores 选中的核依次做，核 0 经 VDPU 公共段的取放、核 1 是顶层电源域不取公共段。模式 0
//      取公共段（核 0）→ 读快照 → "能否为核 n 上电"判定（核 1 记下选哪张上电表）→ 上电表 → 读快照 → 下电表 →
//      读快照 → 放公共段（核 0），不访问窗口；模式 1 在上电之后重读快照做"能否访问核 n"判定，写一行 D 并落盘，
//      再读 0x000、0x018、0x024、0x030、0x034、0x040 与本核 IOMMU 的 DTE_ADDR、STATUS、INT_MASK、AUTO_GATING，
//      全程不写窗口（下电表关闭门控与断电不访问窗口）；模式 2 在判定之后读 VERSION_NUM 做通路核对，强制复位并用
//      设备级空页目录打开本核的一组分页（记下强制复位的长轮询读次数），读打开分页之后的 IOMMU 四个寄存器、CRU
//      复位之前的 DTE_ADDR，执行本核的 CRU 复位表，读复位之后的 DTE_ADDR、STATUS 与 VERSION_NUM，关闭分页再下电。
//      版本 8 在末尾追加 RGA3 段的 81 个字（版本号在 VEPU121 的 7 之上加 1）。
//      单元 9 = IEP2（去隔行）与它的一组 IOMMU（窗口 0xFDBB0000 长 0x1000，IOMMU 组在 +0x800）：探测经 VDPU 公共段与
//      低速段的取放上电（RkgVidVdpuGet / RkgVidVdpuLowGet），不夹在 vdec0 的上下电之间。模式 0 取公共段 →
//      "能否为 IEP2 上电"判定 → 取低速段 → IEP2 上电表 → 立即下电 → 放低速段 → 放公共段，不访问窗口；模式 1 在上下电
//      之间重读快照做"能否访问 IEP2"判定，写一行 D 并落盘，再读 0x008、0x014、0x028、0x02C、0x054 与 IOMMU 组的
//      DTE_ADDR、STATUS、INT_MASK、AUTO_GATING，全程不写窗口；模式 2 在判定之后读 0x054 做通路核对（[31:28] 必须是 2），
//      强制复位并用设备级空页目录打开一组分页（记下强制复位的长轮询读次数），读打开分页之后的 IOMMU 四个寄存器、软复位
//      之前的 STATUS 与 DTE_ADDR，执行软复位表（记下轮询次数与结果），读软复位之后的 STATUS、DTE_ADDR 与 IOMMU STATUS，
//      执行 CRU 复位表，读 CRU 复位之后的 DTE_ADDR、IOMMU STATUS 与 0x054，关闭分页再下电。版本 9 在末尾追加 IEP2 段的
//      46 个字的一部分（段内 45 个有效字 + 1 个补齐字，版本号在 RGA3 的 8 之上加 1），已有字段的偏移逐个不变。
//      探测的流程、失败阶段、返回值与日志行见 docs/video/platform/diagnostics/reference.md；步骤表与快照的
//      寄存器顺序见 docs/video/platform/power-clock/design.md 与 docs/video/platform/platform.md 的 AV1 一节、
//      docs/video/encode/kernel/platform.md 的编码核一节。
//      出参在任何结果下都按已执行到的步骤填写；入口拒绝（单元或模式不合法）不写出参。
// =====================================================================================================================

// 出参的结构版本：3 = 末尾追加 SnapVenc（编码的 CRU 三行），单元 3、4 的探测体写它；单元 0、2 的探测体在
//   video_hw.c 与 video_av1_hw.c，仍写 2（它们的出参没有这一块，前 564 字节的布局与本版本相同）。
//   单元 1 的探测体写版本 4（末尾追加 SnapVdec1，vdec1 快照的三行）：版本号按现行 RKGPU_VIDEO_PROBE_VERSION 加 1，
//   已有字段的偏移不变；单元 0、2、3、4 回的版本不变。
//   单元 5 的探测体写版本 5（末尾追加 VDPU121 段的 43 个字）：版本号在 RKGPU_VIDEO_PROBE_VERSION_VDEC1 之上加 1，
//   避开 vdec1 已经占用的 4；已有字段的偏移逐个不变
//   单元 6 的探测体写版本 6（末尾追加 rkjpegd 段的 43 个字）：版本号在 RKGPU_VIDEO_PROBE_VERSION_V121 之上加 1；
//   已有字段的偏移逐个不变
//   单元 7 的探测体写版本 7（末尾追加 VEPU121 段的 120 个字：段首的 16 项与四个核各 26 项）：版本号在
//   RKGPU_VIDEO_PROBE_VERSION_JPGD 之上加 1；已有字段的偏移逐个不变。单元 0～6 回的版本不变
//   单元 8 的探测体写版本 8（末尾追加 RGA3 段的 81 个字：段首的 1 项与两个核各 40 项）：版本号在
//   RKGPU_VIDEO_PROBE_VERSION_JPEGE 之上加 1；已有字段的偏移逐个不变。单元 0～7 回的版本不变
//   单元 9 的探测体写版本 9（末尾追加 IEP2 段的 46 个字：45 个有效字与 1 个补齐字）：版本号在
//   RKGPU_VIDEO_PROBE_VERSION_RGA3 之上加 1；已有字段的偏移逐个不变。单元 0～8 回的版本不变
#define RKGPU_VIDEO_PROBE_VERSION  3u
#define RKGPU_VIDEO_PROBE_VERSION_VDEC1 (RKGPU_VIDEO_PROBE_VERSION + 1u)
#define RKGPU_VIDEO_PROBE_VERSION_V121  (RKGPU_VIDEO_PROBE_VERSION_VDEC1 + 1u)
#define RKGPU_VIDEO_PROBE_VERSION_JPGD  (RKGPU_VIDEO_PROBE_VERSION_V121 + 1u)
#define RKGPU_VIDEO_PROBE_VERSION_JPEGE (RKGPU_VIDEO_PROBE_VERSION_JPGD + 1u)
#define RKGPU_VIDEO_PROBE_VERSION_RGA3  (RKGPU_VIDEO_PROBE_VERSION_JPEGE + 1u)
#define RKGPU_VIDEO_PROBE_VERSION_IEP2  (RKGPU_VIDEO_PROBE_VERSION_RGA3 + 1u)


#pragma pack(push, 8)
// 入参：单元与模式。reserved 调用方填 0，驱动不核。
typedef struct rkgpu_esc_video_probe_in {
  uint32_t unit;                 // 0 = vdec0，1 = vdec1，2 = AV1，3 = 编码核 0，4 = 编码核 1（经过核 0），
                                 //   5 = VDPU121，6 = rkjpegd，7 = VEPU121 的四个核（按 Parameters\VideoJpegeCores
                                 //   选中的核依次做），8 = RGA3 的两个核（按 Parameters\VideoRgaCores 选中的核
                                 //   依次做），9 = IEP2；其他值 STATUS_INVALID_PARAMETER
  uint32_t mode;                 // 0 = 上电后立即下电；1 = 上电、读寄存器、下电；2 = 上电、复位、打开与关闭分页、
                                 //   读寄存器、下电（单元 2 先做 AV1 的复位与 VSI 分页的关闭再打开；单元 3、4
                                 //   先做编码核的软复位、用设备级空页目录打开两组分页；单元 1 先做 vdec1 的
                                 //   软复位、再用设备级空页目录打开两组分页；单元 5 先做强制复位；单元 6 先做
                                 //   通路核对，再做强制复位；单元 9 先做通路核对，再做强制复位、软复位与 CRU
                                 //   复位）；其他值 STATUS_INVALID_PARAMETER
} rkgpu_esc_video_probe_in;      // 8
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_video_probe_in) == 8, "rkgpu_esc_video_probe_in is 8 bytes");

// 出参 FailStage 的取值：探测停在了哪个阶段（失败阶段与 design.md 步骤表的对应见 diagnostics/reference.md）。
//   9～14 是单元 2 的 AV1 段（判定、序列与读数失败时分不清是 vdec0 还是 AV1 的哪一段，另立六个值）
#define RKGPU_VID_PROBE_STAGE_NONE      0u   // 没有失败
#define RKGPU_VID_PROBE_STAGE_PWRCHK    1u   // "能否上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_UP        2u   // 上电序列；FailStep 是步骤表的步号
#define RKGPU_VID_PROBE_STAGE_ACCCHK    3u   // "能否访问"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_READ      4u   // 读 vdec0 的寄存器（模式 1）；FailOffset 是窗口内偏移
#define RKGPU_VID_PROBE_STAGE_DOWN      5u   // 下电序列
#define RKGPU_VID_PROBE_STAGE_ROLLBACK  6u   // 上电失败后的回退也失败（状态记为"失效"）
#define RKGPU_VID_PROBE_STAGE_RESET     7u   // 复位：软复位的步骤表；硬复位的步骤表与退出复位的确认（模式 2）
#define RKGPU_VID_PROBE_STAGE_MMU       8u   // IOMMU：硬复位之后重新打开两组分页，以及模式 2 的关闭分页
#define RKGPU_VID_PROBE_STAGE_AV1_PWRCHK   9u  // 单元 2："能否为 AV1 上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_AV1_UP      10u  // 单元 2：AV1 上电序列；FailStep 是步骤表的步号
#define RKGPU_VID_PROBE_STAGE_AV1_ACCCHK  11u  // 单元 2："能否访问 AV1"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_AV1_READ    12u  // 单元 2：读 AV1 与 VSI 的寄存器；FailOffset 按项是解码器窗口或 VSI 窗口内偏移
#define RKGPU_VID_PROBE_STAGE_AV1_DOWN    13u  // 单元 2：AV1 下电序列
#define RKGPU_VID_PROBE_STAGE_AV1_ROLLBACK 14u // 单元 2：AV1 上电失败后的回退也失败
#define RKGPU_VID_PROBE_STAGE_AV1_RESET   15u  // 单元 2 模式 2：AV1 的复位表或复位之后的 swreg0 核对；FailStep 为步号
                                               //   或核对项 1（swreg0，FailOffset 是解码器窗口内的偏移）
#define RKGPU_VID_PROBE_STAGE_AV1_MMU     16u  // 单元 2 模式 2：复位之后 VSI 重新打开分页（设备级空目录）；目录的表页
                                               //   分配失败没有失败步（FailStep 为 0）
// 17～25 是单元 3、4 的编码段（判定、序列与读数失败时分不清是哪一核的哪一段，按核另立）
#define RKGPU_VID_PROBE_STAGE_VENC_PWRCHK 17u  // 单元 3、4："能否为编码单元上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_VENC_UP     18u  // 单元 3、4：编码核 0 的上电表；FailStep 是步骤表的步号
#define RKGPU_VID_PROBE_STAGE_VENC_CHK1   19u  // 单元 4："能否为编码核 1 上电"判定（核 0 关回断电也记这一段）；
                                               //   FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_VENC_UP1    20u  // 单元 4：编码核 1 的上电表（含它的回退与核 0 的关闭）；FailStep 是步号
#define RKGPU_VID_PROBE_STAGE_VENC_ACCCHK 21u  // 单元 3、4："能否访问编码核 0/1"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_VENC_READ   22u  // 单元 3、4：读编码核与两组 IOMMU 的 6 个寄存器；FailOffset 按项是编码核
                                               //   窗口（0x000、0x02C）或 IOMMU 组窗口（0x000、0x004、0x040、0x044）内的偏移
#define RKGPU_VID_PROBE_STAGE_VENC_DOWN1  23u  // 单元 4：编码核 1 的下电表；FailStep 是步号
#define RKGPU_VID_PROBE_STAGE_VENC_DOWN0  24u  // 单元 3、4：编码核 0 的下电表（单元 3 的唯一下电表，单元 4 的第二段）
#define RKGPU_VID_PROBE_STAGE_VENC_ROLLBACK 25u // 单元 3、4：编码核的上电失败后的回退也失败（电源状态不明）
// 26～37 是单元 1 的 vdec1 段（公共段取放、判定、序列与读数失败时分不清是哪一段，按段另立）
#define RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_PWRCHK 26u  // 单元 1：公共段取引用的"能否上电"判定（掩码为 0 时的五域判定，
                                                     //   RkgVidVdpuGet 拒绝）；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_UP     27u  // 单元 1：公共段的上电表（RkgVidVdpuGet，回退已完成）；
                                                     //   FailStep 是公共段表的步号
#define RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_ROLLBACK 28u // 单元 1：公共段上电失败后的回退也失败（掩码保持 0，
                                                     //   公共段标失效）；FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_DOWN   29u  // 单元 1：公共段的下电表（RkgVidVdpuPut 清到掩码 0 时执行，
                                                     //   失败标失效）；FailStep 是公共段下电表的步号
#define RKGPU_VID_PROBE_STAGE_VDEC1_PWRCHK      30u  // 单元 1："能否为 vdec1 上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_VDEC1_UP          31u  // 单元 1：vdec1 的上电表；FailStep 是步骤表的步号（1～9）
#define RKGPU_VID_PROBE_STAGE_VDEC1_ROLLBACK    32u  // 单元 1：vdec1 上电失败后的回退也失败（标失效）；FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_VDEC1_ACCCHK      33u  // 单元 1："能否访问 vdec1"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_VDEC1_RESET       34u  // 单元 1 模式 2：复位入口的失败——段 34 覆盖复位入口的软
                                                     //   复位、CRU 复位与读 ID 核对（软复位没有完成时按 CRU 复
                                                     //   位表填步号，读 ID 核对按判定项填；设备级空页目录的表
                                                     //   页分配失败也落在这里，那时 FailStep 为 0）
#define RKGPU_VID_PROBE_STAGE_VDEC1_MMU         35u  // 单元 1 模式 2：两组分页的打开与关闭；
                                                     //   FailStep 是 IOMMU 表的步号；关闭失败时不再下电
#define RKGPU_VID_PROBE_STAGE_VDEC1_READ        36u  // 单元 1：读 vdec1 窗口的 11 个寄存器；FailStep 是读数项的
                                                     //   序号（1 产品号、2 组 0 STATUS、3 组 1 STATUS），FailOffset
                                                     //   是 vdec1 窗口内的偏移
#define RKGPU_VID_PROBE_STAGE_VDEC1_DOWN        37u  // 单元 1：vdec1 的下电表；FailStep 是步号
// 38～50 是单元 5 的 VDPU121 段（公共段与低速段的取放、判定、序列与读数失败时分不清是哪一段，按段另立）
#define RKGPU_VID_PROBE_STAGE_V121_VDPU_PWRCHK   38u  // 单元 5：公共段取引用的"能否上电"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_V121_VDPU_UP       39u  // 单元 5：公共段的上电表（RkgVidVdpuGet，回退已完成）；
                                                       //   FailStep 是公共段表的步号
#define RKGPU_VID_PROBE_STAGE_V121_VDPU_ROLLBACK 40u  // 单元 5：公共段上电失败后的回退也失败（掩码保持 0，
                                                       //   公共段标失效）；FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_V121_VDPU_DOWN     41u  // 单元 5：公共段的下电表（RkgVidVdpuPut 清到掩码 0 时执行，
                                                       //   失败标失效）；FailStep 是公共段下电表的步号
#define RKGPU_VID_PROBE_STAGE_V121_LOW_GET       42u  // 单元 5：低速段的取（RkgVidVdpuLowGet 执行上电表时）；
                                                       //   FailStep 是低速段上电表的步号
#define RKGPU_VID_PROBE_STAGE_V121_LOW_PUT       43u  // 单元 5：低速段的放（RkgVidVdpuLowPut 执行下电表时）；
                                                       //   FailStep 是低速段下电表的步号
#define RKGPU_VID_PROBE_STAGE_V121_PWRCHK        44u  // 单元 5："能否为 VDPU121 上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_V121_UP            45u  // 单元 5：VDPU121 的上电表；FailStep 是步骤表的步号（1～3）
#define RKGPU_VID_PROBE_STAGE_V121_ROLLBACK      46u  // 单元 5：VDPU121 的上电表失败且回退也失败（标失效）；
                                                       //   FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_V121_ACCCHK        47u  // 单元 5："能否访问 VDPU121"判定；FailStep 是判定项的序号（1～3）
#define RKGPU_VID_PROBE_STAGE_V121_GUARD         48u  // 单元 5：读写通路的核对表（读 0x4DC，读数为全 1 时失败）；
                                                       //   FailStep 是表的步号
#define RKGPU_VID_PROBE_STAGE_V121_MMU           49u  // 单元 5 模式 2：强制复位并打开分页、关闭分页；
                                                       //   FailStep 是 IOMMU 表的步号（强制复位是 10～13）
#define RKGPU_VID_PROBE_STAGE_V121_DOWN          50u  // 单元 5：VDPU121 的下电表；FailStep 是步号
// 51～61 是单元 6 的 rkjpegd 段（公共段的取放、判定、序列与读数失败时分不清是哪一段，按段另立）
#define RKGPU_VID_PROBE_STAGE_JPGD_VDPU_PWRCHK   51u  // 单元 6：公共段取引用的"能否上电"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_JPGD_VDPU_UP       52u  // 单元 6：公共段的上电表（RkgVidVdpuGet，回退已完成）；
                                                       //   FailStep 是公共段表的步号
#define RKGPU_VID_PROBE_STAGE_JPGD_VDPU_ROLLBACK 53u  // 单元 6：公共段上电失败后的回退也失败（掩码保持 0，
                                                       //   公共段标失效）；FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_JPGD_VDPU_DOWN     54u  // 单元 6：公共段的下电表（RkgVidVdpuPut 清到掩码 0 时执行，
                                                       //   失败标失效）；FailStep 是公共段下电表的步号
#define RKGPU_VID_PROBE_STAGE_JPGD_PWRCHK        55u  // 单元 6："能否为 rkjpegd 上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_JPGD_UP            56u  // 单元 6：rkjpegd 的上电表；FailStep 是步骤表的步号（1～5）
#define RKGPU_VID_PROBE_STAGE_JPGD_ROLLBACK      57u  // 单元 6：rkjpegd 的上电表失败且回退也失败（标失效）；
                                                       //   FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_JPGD_ACCCHK        58u  // 单元 6："能否访问 rkjpegd"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_JPGD_PATH          59u  // 单元 6 模式 2：读 0x000 的通路核对（产品号不在
                                                       //   (Id >> 16) == 0xDB1F 且 Id < 0xDB1F0006 之外时失败）；
                                                       //   FailStep 为 1，FailOffset 是窗口内 0x000
#define RKGPU_VID_PROBE_STAGE_JPGD_MMU           60u  // 单元 6 模式 2：强制复位并打开一组分页、关闭分页；
                                                       //   FailStep 是 IOMMU 表的步号（强制复位是 10～13）
#define RKGPU_VID_PROBE_STAGE_JPGD_DOWN          61u  // 单元 6：rkjpegd 的下电表；FailStep 是步号
// 62～74 是单元 7 的 VEPU121 段（公共段与低速段的取放、每核的判定、序列与读数失败；四核依次做，失败的那个核由
//   驱动日志的 "video: jpe<n> ..." 行指出）
#define RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_PWRCHK   62u  // 单元 7：公共段取引用的"能否上电"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_UP       63u  // 单元 7：公共段的上电表（RkgVidVdpuGet，回退已完成）；
                                                       //   FailStep 是公共段表的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_ROLLBACK 64u  // 单元 7：公共段上电失败后的回退也失败（掩码保持 0，
                                                       //   公共段标失效）；FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_DOWN     65u  // 单元 7：公共段的下电表（RkgVidVdpuPut 清到掩码 0 时执行，
                                                       //   失败标失效）；FailStep 是公共段下电表的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_LOW_GET       66u  // 单元 7：低速段的取（RkgVidVdpuLowGet 执行上电表时）；
                                                       //   FailStep 是低速段上电表的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_LOW_PUT       67u  // 单元 7：低速段的放（RkgVidVdpuLowPut 执行下电表时）；
                                                       //   FailStep 是低速段下电表的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_PWRCHK        68u  // 单元 7："能否为核 n 上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_JPEGE_UP            69u  // 单元 7：核 n 的上电表；FailStep 是步骤表的步号（1～3）
#define RKGPU_VID_PROBE_STAGE_JPEGE_ROLLBACK      70u  // 单元 7：核 n 的上电表失败且回退也失败（标失效）；
                                                       //   FailStep 是回退切片里的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_ACCCHK        71u  // 单元 7："能否访问核 n"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_JPEGE_GUARD         72u  // 单元 7：读写通路的核对表（读 0x1B4，读数为全 1 时失败）；
                                                       //   FailStep 是表的步号
#define RKGPU_VID_PROBE_STAGE_JPEGE_MMU           73u  // 单元 7 模式 2：强制复位并打开一组分页、关闭分页；
                                                       //   FailStep 是 IOMMU 表的步号（强制复位是 10～13）
#define RKGPU_VID_PROBE_STAGE_JPEGE_DOWN          74u  // 单元 7：核 n 的下电表；FailStep 是步号
// 75～85 是单元 8 的 RGA3 段（日志的 "video: rga<n> ..." 前缀）。核 0 经公共段、核 1 是顶层域不取公共段
#define RKGPU_VID_PROBE_STAGE_RGA3_VDPU_PWRCHK    75u  // 单元 8：核 0 取公共段时的"能否上电"判定；FailStep 是判定项
#define RKGPU_VID_PROBE_STAGE_RGA3_VDPU_UP        76u  // 单元 8：核 0 的公共段上电表（RkgVidVdpuGet）；FailStep 是步号
#define RKGPU_VID_PROBE_STAGE_RGA3_VDPU_ROLLBACK  77u  // 单元 8：公共段上电失败后的回退也失败；引用没有取到
#define RKGPU_VID_PROBE_STAGE_RGA3_VDPU_DOWN      78u  // 单元 8：放公共段失败（RkgVidVdpuPut 清到 0 时的下电表）
#define RKGPU_VID_PROBE_STAGE_RGA3_PWRCHK         79u  // 单元 8："能否为核 n 上电"判定；FailStep 是判定项的序号
#define RKGPU_VID_PROBE_STAGE_RGA3_UP             80u  // 单元 8：核 n 的上电表（核 1 按判定选完整表或固件已上电表）
#define RKGPU_VID_PROBE_STAGE_RGA3_ROLLBACK       81u  // 单元 8：核 n 的上电失败后的回退也失败；核已标为失效
#define RKGPU_VID_PROBE_STAGE_RGA3_ACCCHK         82u  // 单元 8："能否访问核 n"判定；FailStep 是判定项的序号（1～7）
#define RKGPU_VID_PROBE_STAGE_RGA3_PATH           83u  // 单元 8：读写通路的核对（读 VERSION_NUM，[31:20] 不是 0x300）
#define RKGPU_VID_PROBE_STAGE_RGA3_MMU            84u  // 单元 8 模式 2：强制复位并打开分页、关闭分页；FailStep 是
                                                        //   IOMMU 表的步号（强制复位是 10～13）
#define RKGPU_VID_PROBE_STAGE_RGA3_DOWN           85u  // 单元 8：核 n 的下电表；FailStep 是步号
// 86～98 是单元 9 的 IEP2 段（公共段与低速段的取放、判定、序列与读数失败时分不清是哪一段，按段另立）
#define RKGPU_VID_PROBE_STAGE_IEP2_VDPU_PWRCHK    86u  // 单元 9：公共段取引用的"能否上电"判定；FailStep 是判定项的序号（1～5）
#define RKGPU_VID_PROBE_STAGE_IEP2_VDPU_UP        87u  // 单元 9：公共段的上电表（RkgVidVdpuGet，回退已完成）；FailStep 是步号
#define RKGPU_VID_PROBE_STAGE_IEP2_VDPU_ROLLBACK  88u  // 单元 9：公共段上电失败后的回退也失败；引用没有取到
#define RKGPU_VID_PROBE_STAGE_IEP2_VDPU_DOWN      89u  // 单元 9：放公共段失败（RkgVidVdpuPut 清到 0 时的下电表）
#define RKGPU_VID_PROBE_STAGE_IEP2_LOW_GET        90u  // 单元 9：低速段的取（RkgVidVdpuLowGet 执行上电表时）
#define RKGPU_VID_PROBE_STAGE_IEP2_LOW_PUT        91u  // 单元 9：低速段的放（RkgVidVdpuLowPut 执行下电表时）
#define RKGPU_VID_PROBE_STAGE_IEP2_PWRCHK         92u  // 单元 9："能否为 IEP2 上电"判定；FailStep 是判定项的序号（1～4）
#define RKGPU_VID_PROBE_STAGE_IEP2_UP             93u  // 单元 9：IEP2 的上电表；FailStep 是步骤表的步号（1～4）
#define RKGPU_VID_PROBE_STAGE_IEP2_ROLLBACK       94u  // 单元 9：IEP2 的上电表失败且回退也失败（标失效）；FailStep 是步号
#define RKGPU_VID_PROBE_STAGE_IEP2_ACCCHK         95u  // 单元 9："能否访问 IEP2"判定；FailStep 是判定项的序号（1～6）
#define RKGPU_VID_PROBE_STAGE_IEP2_PATH           96u  // 单元 9：读写通路的核对（读 0x054，[31:28] 不是 2）
#define RKGPU_VID_PROBE_STAGE_IEP2_MMU            97u  // 单元 9 模式 2：强制复位并打开一组分页、关闭分页；FailStep 是
                                                       //   IOMMU 表的步号（强制复位是 10～13）。软复位表的步号不进本阶段：
                                                       //   软复位等不到时只记轮询次数与结果（SoftPolls、SoftOk）与一行 E，
                                                       //   不改 Result（开发板判据任一结果都算通过）
#define RKGPU_VID_PROBE_STAGE_IEP2_DOWN           98u  // 单元 9：IEP2 的下电表；FailStep 是步号

// Snap 的三行：上电前、上电后、下电后（行内的 23 个寄存器按 RKG_VID_SNAP 字段的声明顺序平铺）
#define RKGPU_VID_PROBE_SNAP_BEFORE     0u
#define RKGPU_VID_PROBE_SNAP_ON         1u
#define RKGPU_VID_PROBE_SNAP_AFTER      2u
#define RKGPU_VID_PROBE_SNAP_ROWS       3u
#define RKGPU_VID_PROBE_SNAP_REGS       23u

// SnapAv1 的三行与 Snap 同名的三个时刻（单元 2）：vdec0 的上电序列之后 AV1 的上电序列之前、AV1 的上电序列
//   之后（模式 1 的"能否访问 AV1"判定用这一份）、探测收尾。行内的 17 个寄存器按 RKG_VID_AV1_SNAP 字段的
//   声明顺序平铺（video_av1_calc.h 的 RkgVidAv1SnapFlatten）；单元 0 的探测不执行 AV1 的序列，三行全 0
#define RKGPU_VID_PROBE_SNAP_AV1_REGS   17u

// SnapVenc 的三行（单元 3、4）与 Snap 同名的三个时刻：上电表之前、上电表之后（单元 4 是两核都上电之后）、
//   下电表之后。行内的 6 个寄存器是编码核专用的 CRU，按 RKG_VID_VENC_SNAP 字段的顺序平铺
//   （video_venc_calc.h 的 RkgVidVencCruFlatten）：CLKSEL_CON(102)、CLKSEL_CON(104)、GATE_CON(47)、
//   GATE_CON(48)、SOFTRST_CON(47)、SOFTRST_CON(48)。编码核的电源域状态在 Snap 的三行里（PMU 的 0x14C、0x290
//   与 vdec0 同名同义）；单元 0、2 的探测不执行编码的序列，这三行全 0
#define RKGPU_VID_PROBE_SNAP_VENC_REGS  6u

// SnapVdec1 的三行（单元 1）与 Snap 同名的三个时刻：取公共段之前（"能否为 vdec1 上电"的判定用第一行）、vdec1 的
//   上电表之后（"能否访问 vdec1"的判定用这一行）、下电之后（模式 2 关闭分页失败时反映带电的实际状态）。行内的
//   17 个寄存器按 RKG_VID_VDEC1_SNAP 字段的声明顺序平铺（video_vdec1_calc.h 的 RkgVidVdec1SnapFlatten）：PMU 的
//   9 个与 vdec0 快照同名同义、vdec1 的 CRU 四个 CLKSEL_CON(93)、CLKSEL_CON(94)、GATE_CON(41)、SOFTRST_CON(41)、
//   GPLL 四个；PD_RKVDEC1 与 PD_VDPU 的状态按 PMU 的位读。单元 0、2、3、4 的探测不执行 vdec1 的序列，三行全 0
#define RKGPU_VID_PROBE_SNAP_VDEC1_REGS 17u

// VDPU121 段（单元 5，版本 5 追加）：43 个 uint32，列的是三项 CRU 读数、三个解码段寄存器、强制复位之前与打开分页
//   之后的 IOMMU 四个寄存器、软复位的 10 次读、软复位前后的 DTE_ADDR、强制复位的读次数与清缓存寄存器的读数。
//   字段的次序与相对偏移见结构里的注释（脚本 v121_ref.py 第 3 节）。单元 0～4 的探测不执行 VDPU121 的序列，整段全 0
#define RKGPU_VID_PROBE_V121_WORDS      43u
#define RKGPU_VID_PROBE_SNAP_V121_CRU   6u   // 每一组 CRU 读数：CLKSEL_CON(98)、(99)、GATE_CON(44)、(45)、SOFTRST_CON(44)、(45)

// rkjpegd 段（单元 6，版本 6 追加）：43 个 uint32，列的是三项 CRU 读数、B5 的三个窗口寄存器、强制复位之前与打开
//   分页之后的 IOMMU 四个寄存器、软复位的 10 次读、软复位前后的 DTE_ADDR 与软复位之后的 STATUS、强制复位的读次数。
//   字段的次序与相对偏移见结构里的注释（脚本 jpgd_ref.py 第 8 节）。单元 0～5 的探测不执行 rkjpegd 的序列，整段全 0
#define RKGPU_VID_PROBE_JPGD_WORDS      43u
#define RKGPU_VID_PROBE_SNAP_JPGD_CRU   6u   // 每一组 CRU 读数：CLKSEL_CON(98)、(99)、GATE_CON(44)、(45)、SOFTRST_CON(44)、(45)

// VEPU121 段（单元 7，版本 7 追加）：120 个 uint32 = 段首 16 项 + 四个核各 26 项（104 字节）。段首的 16 项是
//   JpeCoreMask 与三组五项 CRU 读数（Common = 取公共段之后、Low = 取低速段之后、End = 放低速段之后）；
//   核 n 的 26 项是上电与下电之后的 CRU 读数、B1 的三个寄存器、B2 的两组 IOMMU 四个寄存器、B3 的强制复位读次数、
//   B4 的 CRU 复位前后读数与 B5 的清缓存读数。字段的次序与相对偏移见结构里的注释（脚本 vjk_ref.py 第 8 节）。
//   单元 0～6 的探测不执行 VEPU121 的序列，整段全 0
#define RKGPU_VID_PROBE_JPEGE_WORDS      120u
#define RKGPU_VID_PROBE_JPEGE_HEADER     16u  // JpeCoreMask + 三组 × 5 项 CRU 读数
#define RKGPU_VID_PROBE_JPEGE_CRU        5u   // 每组：CLKSEL_CON(98)、GATE_CON(44)、(45)、SOFTRST_CON(44)、(45)
#define RKGPU_VID_PROBE_JPEGE_CORES      4u   // 四个核各一段
#define RKGPU_VID_PROBE_JPEGE_CORE_WORDS 26u  // 每核一段 26 个 uint32（104 字节）

#pragma pack(push, 8)
// VEPU121 一个核的一段（104 字节）：相对段首的偏移写在每行末。上电那一组在上电表之后读，下电那一组在下电表之后读；
//   没有执行到的那一组全 0
typedef struct _rkgpu_esc_video_probe_core {
  uint32_t CruUpClksel98;       //   +0  上电表之后的 CLKSEL_CON(98)
  uint32_t CruUpGate44;         //   +4  上电表之后的 GATE_CON(44)
  uint32_t CruUpGate45;         //   +8  上电表之后的 GATE_CON(45)
  uint32_t CruUpRst44;          //  +12  上电表之后的 SOFTRST_CON(44)
  uint32_t CruUpRst45;          //  +16  上电表之后的 SOFTRST_CON(45)
  uint32_t CruDownClksel98;     //  +20  下电表之后的 CLKSEL_CON(98)
  uint32_t CruDownGate44;       //  +24  下电表之后的 GATE_CON(44)
  uint32_t CruDownGate45;       //  +28  下电表之后的 GATE_CON(45)
  uint32_t CruDownRst44;        //  +32  下电表之后的 SOFTRST_CON(44)
  uint32_t CruDownRst45;        //  +36  下电表之后的 SOFTRST_CON(45)
  uint32_t IntStatus;           //  +40  B1：模式 1 的 0x1B4（中断与状态）原值
  uint32_t EncCtrl;             //  +44  B1：模式 1 的 0x19C（启动与格式）原值
  uint32_t StrmLimit;           //  +48  B1：模式 1 的 0x0D4（码流长度）原值
  uint32_t MmuPreDte;           //  +52  B2 模式 1：强制复位之前 IOMMU 组的 DTE_ADDR（0x800）
  uint32_t MmuPreStatus;        //  +56  同上，STATUS（0x804）
  uint32_t MmuPreIntMask;       //  +60  同上，INT_MASK（0x81C）
  uint32_t MmuPreAutoGating;    //  +64  同上，AUTO_GATING（0x824）
  uint32_t MmuOnDte;            //  +68  B2 模式 2：打开一组分页之后的 DTE_ADDR
  uint32_t MmuOnStatus;         //  +72  同上，STATUS
  uint32_t MmuOnIntMask;        //  +76  同上，INT_MASK
  uint32_t MmuOnAutoGating;     //  +80  同上，AUTO_GATING
  uint32_t ForceResetPolls;     //  +84  B3 模式 2：强制复位完成的长轮询读 DTE_ADDR 的次数（上限 1000）
  uint32_t DtePreRst;           //  +88  B4 模式 2：CRU 复位之前的 DTE_ADDR
  uint32_t DtePostRst;          //  +92  B4 模式 2：CRU 复位之后的 DTE_ADDR（归 0 说明 CRU 复位清了 IOMMU）
  uint32_t StatusPostRst;       //  +96  B4 模式 2：CRU 复位之后的 STATUS
  uint32_t ClrCache;            // +100  B5 模式 1：清缓存寄存器 0xC10 的读数
} rkgpu_esc_video_probe_core;     // 104
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_video_probe_core) == RKGPU_VID_PROBE_JPEGE_CORE_WORDS * sizeof(uint32_t),
                      "the VEPU121 probe core segment is 26 words");

// RGA3 段（单元 8，版本 8 追加）：81 个 uint32 = 段首 1 项（RgaCoreMask）+ 两个核各 40 项（160 字节）。核 n 的 40 项是
//   上电路径、三组六项 CRU 快照（上电表之前、上电表之后、下电表之后）、窗口的六个寄存器、强开分页前后的 IOMMU 各四个、
//   强制复位的读次数、CRU 复位前后的 DTE_ADDR 与复位之后的 STATUS、CRU 复位之后的版本号与这一核失败时的阶段与步号。
//   未选中的核整段写 0；单元 0～7 的探测不执行 RGA3 的序列，整段全 0。字段的次序与相对偏移见结构里的注释
#define RKGPU_VID_PROBE_RGA3_WORDS       81u
#define RKGPU_VID_PROBE_RGA3_HEADER      1u   // RgaCoreMask
#define RKGPU_VID_PROBE_RGA3_CORES       2u   // 两个核各一段
#define RKGPU_VID_PROBE_RGA3_CORE_WORDS  40u  // 每核一段 40 个 uint32（160 字节）
#define RKGPU_VID_PROBE_RGA3_CRU         6u   // 每组快照：CLKSEL_CON(100)、(174)、GATE_CON(45)、(76)、SOFTRST_CON(45)、(76)

#pragma pack(push, 8)
// RGA3 一个核的一段（160 字节）：相对段首的偏移写在每行末。三组快照在核 0 取公共段之后/核 1 直接读（上电表之前）、
//   上电表之后、下电表之后；没有执行到的那一组全 0
typedef struct _rkgpu_esc_video_probe_rga3 {
  uint32_t Path;                //   +0  上电路径：0 = 完整上电表，1 = 固件已上电表，0xFF = 没有上电
  uint32_t CruPre[6];           //   +4  上电表之前的 CLKSEL_CON(100)、CLKSEL_CON(174)、GATE_CON(45)、
                                //        GATE_CON(76)、SOFTRST_CON(45)、SOFTRST_CON(76)
  uint32_t CruUp[6];            //  +28  上电表之后的同六个寄存器
  uint32_t CruDown[6];          //  +52  下电表之后的同六个寄存器
  uint32_t SysCtrl;             //  +76  模式 1：0x000 SYS_CTRL
  uint32_t Version;             //  +80  模式 1、2：0x018 VERSION_NUM（模式 2 是通路核对读到的值）
  uint32_t IntRaw;              //  +84  模式 1：0x024 INT_RAW
  uint32_t RoSrst;              //  +88  模式 1：0x030 RO_SRST
  uint32_t Status0;             //  +92  模式 1：0x034 STATUS0
  uint32_t CmdState;            //  +96  模式 1：0x040 CMD_STATE
  uint32_t MmuPreDte;           // +100  模式 1：本核 IOMMU 的 DTE_ADDR（0xF00）
  uint32_t MmuPreStatus;        // +104  模式 1：0xF04 STATUS
  uint32_t MmuPreIntMask;       // +108  模式 1：0xF1C INT_MASK
  uint32_t MmuPreAutoGating;    // +112  模式 1：0xF24 AUTO_GATING
  uint32_t MmuOnDte;            // +116  模式 2：打开分页之后的 DTE_ADDR
  uint32_t MmuOnStatus;         // +120  模式 2：打开分页之后的 STATUS
  uint32_t MmuOnIntMask;        // +124  模式 2：打开分页之后的 INT_MASK
  uint32_t MmuOnAutoGating;     // +128  模式 2：打开分页之后的 AUTO_GATING
  uint32_t ForceResetPolls;     // +132  模式 2：强制复位完成的长轮询读 DTE_ADDR 的次数（上限 1000）
  uint32_t DtePreRst;           // +136  模式 2：CRU 复位之前的 DTE_ADDR
  uint32_t DtePostRst;          // +140  模式 2：CRU 复位之后的 DTE_ADDR（归 0 说明 CRU 复位清了 IOMMU）
  uint32_t StatusPostRst;       // +144  模式 2：CRU 复位之后的 STATUS
  uint32_t VerPostRst;          // +148  模式 2：CRU 复位之后的 VERSION_NUM
  uint32_t FailStage;           // +152  这一核失败时的阶段（RKGPU_VID_PROBE_STAGE_RGA3_*）；0 = 没有失败
  uint32_t FailStep;            // +156  这一核失败时的步号或判定项序号；0 = 没有失败
} rkgpu_esc_video_probe_rga3;   // 160
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_video_probe_rga3) == RKGPU_VID_PROBE_RGA3_CORE_WORDS * sizeof(uint32_t),
                      "the RGA3 probe core segment is 40 words");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, CruPre) == 4 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, CruUp) == 28 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, CruDown) == 52 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, SysCtrl) == 76 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, MmuPreDte) == 100 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, MmuOnDte) == 116 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, ForceResetPolls) == 132 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, DtePreRst) == 136 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_rga3, FailStage) == 152,
                      "video_probe.RGA3 core block: cru rows at +4/+28/+52, the window reads at +76, the iommu rows "
                      "at +100 and +116, force reset polls at +132, dte at +136, fail at +152");

// IEP2 段（单元 9，版本 9 追加）：46 个 uint32（184 字节）= 45 个有效字 + 1 个补齐字。45 个有效字是上电路径、
//   三组六项 CRU 快照（上电表之前、上电表之后、下电表之后）、窗口的五个读数、强制复位之前与打开分页之后的 IOMMU
//   各四个寄存器、强制复位的读次数、软复位的轮询次数与结果、软复位前后的 STATUS 与 DTE_ADDR、软复位之后的 IOMMU
//   STATUS、CRU 复位之后的 DTE_ADDR、IOMMU STATUS 与版本号、这一单元失败时的阶段与步号。单元 0～8 的探测不执行
//   IEP2 的序列，整段全 0。字段的次序与相对偏移见结构里的注释
#define RKGPU_VID_PROBE_IEP2_WORDS       46u  // 45 个有效字 + 1 个补齐字（184 字节，8 字节对齐）
#define RKGPU_VID_PROBE_IEP2_CRU         6u   // 每组快照：CLKSEL_CON(98)、(99)、GATE_CON(44)、(45)、SOFTRST_CON(44)、(45)

#pragma pack(push, 8)
// IEP2 的一段（184 字节）：相对段首的偏移写在每行末。三组快照在取低速段之后/上电表之前、上电表之后、下电表之后读；
//   没有执行到的那一组全 0
typedef struct _rkgpu_esc_video_probe_iep2 {
  uint32_t Path;                //   +0  上电路径：0 = 没有上电，1 = 上电表已完成
  uint32_t CruPre[6];           //   +4  上电表之前的 CLKSEL_CON(98)、CLKSEL_CON(99)、GATE_CON(44)、
                                //        GATE_CON(45)、SOFTRST_CON(44)、SOFTRST_CON(45)
  uint32_t CruUp[6];            //  +28  上电表之后的同六个寄存器
  uint32_t CruDown[6];          //  +52  下电表之后的同六个寄存器
  uint32_t WorkMode;            //  +76  模式 1：0x008 WORK_MODE
  uint32_t Status;              //  +80  模式 1：0x014 STATUS
  uint32_t IntSts;              //  +84  模式 1：0x028 INT_STS
  uint32_t IntRaw;              //  +88  模式 1：0x02C INT_RAW_STS
  uint32_t Version;             //  +92  模式 1、2：0x054 IEP_VERSION_INFO（模式 2 是通路核对读到的值）
  uint32_t MmuPreDte;           //  +96  模式 1：IOMMU 组的 DTE_ADDR（0x800，强制复位之前）
  uint32_t MmuPreStatus;        // +100  模式 1：0x804 STATUS
  uint32_t MmuPreIntMask;       // +104  模式 1：0x81C INT_MASK
  uint32_t MmuPreAutoGating;    // +108  模式 1：0x824 AUTO_GATING
  uint32_t MmuOnDte;            // +112  模式 2：打开分页之后的 DTE_ADDR
  uint32_t MmuOnStatus;         // +116  模式 2：打开分页之后的 STATUS
  uint32_t MmuOnIntMask;        // +120  模式 2：打开分页之后的 INT_MASK
  uint32_t MmuOnAutoGating;     // +124  模式 2：打开分页之后的 AUTO_GATING
  uint32_t ForceResetPolls;     // +128  模式 2：强制复位完成的长轮询读 DTE_ADDR 的次数（上限 1000）
  uint32_t SoftPolls;           // +132  模式 2：软复位轮询 STATUS 的 bit0 的读次数（上限 100）
  uint32_t SoftOk;              // +136  模式 2：软复位的结果：1 = 完成，0 = 停在软复位表
  uint32_t StatusPreSoftRst;    // +140  模式 2：软复位之前的 0x014 STATUS
  uint32_t DtePreSoftRst;       // +144  模式 2：软复位之前的 IOMMU 组 DTE_ADDR
  uint32_t StatusPostSoftRst;   // +148  模式 2：软复位之后的 0x014 STATUS
  uint32_t DtePostSoftRst;      // +152  模式 2：软复位之后的 IOMMU 组 DTE_ADDR（归 0 说明软复位清了 IOMMU）
  uint32_t MmuStatusPostSoftRst;// +156  模式 2：软复位之后的 IOMMU 组 STATUS
  uint32_t DtePostRst;          // +160  模式 2：CRU 复位之后的 DTE_ADDR（归 0 说明 CRU 复位清了 IOMMU）
  uint32_t StatusPostRst;       // +164  模式 2：CRU 复位之后的 IOMMU 组 STATUS
  uint32_t VerPostRst;          // +168  模式 2：CRU 复位之后的 0x054 版本号
  uint32_t FailStage;           // +172  这一单元失败时的阶段（RKGPU_VID_PROBE_STAGE_IEP2_*）；0 = 没有失败
  uint32_t FailStep;            // +176  这一单元失败时的步号或判定项序号；0 = 没有失败
  uint32_t Reserved;            // +180  恒 0，补齐到 8 字节对齐
} rkgpu_esc_video_probe_iep2;   // 184
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_IEP2_WORDS == 46u && RKGPU_VID_PROBE_IEP2_CRU == 6u &&
                      sizeof(rkgpu_esc_video_probe_iep2) == RKGPU_VID_PROBE_IEP2_WORDS * sizeof(uint32_t),
                      "the IEP2 probe segment is 46 words (45 valid + 1 pad)");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, CruPre) == 4 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, CruUp) == 28 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, CruDown) == 52 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, WorkMode) == 76 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, Version) == 92 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, MmuPreDte) == 96 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, MmuOnDte) == 112 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, ForceResetPolls) == 128 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, SoftPolls) == 132 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, StatusPreSoftRst) == 140 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, DtePostRst) == 160 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, FailStage) == 172 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_iep2, Reserved) == 180,
                      "video_probe.IEP2 segment: cru rows at +4/+28/+52, the window reads at +76..+92, the iommu "
                      "rows at +96 and +112, force reset polls at +128, soft reset at +132, the reset reads from "
                      "+140, dte at +160, fail at +172, pad at +180");

#pragma pack(push, 8)
typedef struct _rkgpu_esc_video_probe_out {
  uint32_t Version;              //   0 结构版本：单元 9 取 9（RKGPU_VIDEO_PROBE_VERSION_IEP2），单元 8 取 8
                                 //     （RKGPU_VIDEO_PROBE_VERSION_RGA3），单元 7 取 7
                                 //     （RKGPU_VIDEO_PROBE_VERSION_JPEGE），单元 6 取 6
                                 //     （RKGPU_VIDEO_PROBE_VERSION_JPGD），单元 5 取 5，单元 1 取 4
                                 //     （RKGPU_VIDEO_PROBE_VERSION_VDEC1），单元 3、4 取 3
                                 //     （RKGPU_VIDEO_PROBE_VERSION），单元 0、2 的探测体仍取 2
  uint32_t Result;               //   4 探测结果（NTSTATUS 数值；信封 status 为 SUCCESS 时有效）
  uint32_t FailStage;            //   8 失败的阶段（RKGPU_VID_PROBE_STAGE_*）
  uint32_t FailStep;             //  12 步号或判定项的序号（按 FailStage；没有失败时 0）
  uint32_t FailOffset;           //  16 失败时访问的寄存器在 PMU 或 CRU 内的偏移；Stage 4 是 vdec0 窗口内的偏移；
                                 //     Stage 12 与 15 按项是 AV1 解码器窗口或 VSI 窗口内的偏移（15 的 swreg0 核对
                                 //     是解码器窗口 0x000），Stage 16 是 VSI 窗口内的偏移；Stage 22 按项是编码核
                                 //     窗口（0x000、0x02C）或它的 IOMMU 组窗口（0x000、0x004、0x040、0x044）内的偏移；
                                 //     Stage 34、35、36 按项是 vdec1 窗口（0xFDC48000）内的偏移（36 是产品号 0x100
                                 //     或组窗口 0x700、0x704、0x740、0x744）
  uint32_t FailExpect;           //  20 期望值（判定失败没有期望值，为 0）
  uint32_t FailValue;            //  24 最后一次读数（判定失败时是判定寄存器的读数）
  uint32_t ElapsedUs;            //  28 整个探测的耗时（微秒）
  uint32_t Snap[3][23];          //  32 上电前、上电后、下电后的 vdec0 快照；没有执行到的行全 0。单元 1、2、3、4 的
                                 //     探测也填这三行（PMU 的同名寄存器对各单元是同一组）
  uint32_t HwId;                 // 308 模式 1 的读数：单元 0 是 vdec0 function 段偏移 0，单元 1 是 vdec1 的产品号
                                 //     （同一布局），单元 2 是 AV1 的 swreg0，单元 3、4 是编码核的 0x000；
                                 //     没读到或模式 0 为 0
  uint32_t Mmu[2][5];            // 312 模式 1 的读数：单元 0 是两组 IOMMU 的 DTE_ADDR、STATUS、PAGE_FAULT_ADDR、
                                 //     INT_STATUS、AUTO_GATING；单元 1 是 Mmu[g][0] = 组 g 的 DTE_ADDR、
                                 //     Mmu[g][1] = 组 g 的 STATUS（vdec1 窗口 +0x700、+0x740），其余 6 格恒 0；
                                 //     单元 2 是 Mmu[0][0..2] = VSI 的 0x388、0x384、0x380，Mmu[0][3..4] 与
                                 //     Mmu[1] 恒 0；单元 3、4 同单元 1 的两格
  uint32_t Reserved[2];          // 352 恒 0（补齐到 8 字节对齐）
  uint32_t SnapAv1[3][17];       // 360 单元 2 的 AV1 快照：vdec0 上电之后、AV1 上电之后、探测收尾；单元 0 全 0
  uint32_t Reserved2;            // 564 恒 0（补齐到 8 字节对齐）
  uint32_t SnapVenc[3][6];       // 568 单元 3、4 的编码 CRU 快照（版本 3 追加）：上电表之前、上电表之后、下电表
                                 //     之后；单元 0、2 全 0
  uint32_t SnapVdec1[3][17];     // 640 单元 1 的 vdec1 快照（版本 4 追加）：取公共段之前、上电表之后、下电之后；
                                 //     单元 0、2、3、4 全 0
  uint32_t Reserved3;            // 844 恒 0（补齐到 8 字节对齐）
  // 848 单元 5 的 VDPU121 段（版本 5 追加，43 个字，相对段首的偏移写在每行末）。三项 CRU 读数的时刻：取公共段之后、
  //     上电表之前；上电表之后；下电表之后、放低速段之前。单元 0～4 的探测不执行 VDPU121 的序列，整段全 0
  uint32_t V121CruPreClksel98;       // 848  +0    CLKSEL_CON(98)
  uint32_t V121CruPreClksel99;       // 852  +4    CLKSEL_CON(99)
  uint32_t V121CruPreGate44;         // 856  +8    GATE_CON(44)
  uint32_t V121CruPreGate45;         // 860  +12   GATE_CON(45)
  uint32_t V121CruPreRst44;          // 864  +16   SOFTRST_CON(44)
  uint32_t V121CruPreRst45;          // 868  +20   SOFTRST_CON(45)
  uint32_t V121CruUpClksel98;        // 872  +24
  uint32_t V121CruUpClksel99;        // 876  +28
  uint32_t V121CruUpGate44;          // 880  +32
  uint32_t V121CruUpGate45;          // 884  +36
  uint32_t V121CruUpRst44;           // 888  +40
  uint32_t V121CruUpRst45;           // 892  +44
  uint32_t V121CruDownClksel98;      // 896  +48
  uint32_t V121CruDownClksel99;      // 900  +52
  uint32_t V121CruDownGate44;        // 904  +56
  uint32_t V121CruDownGate45;        // 908  +60
  uint32_t V121CruDownRst44;         // 912  +64
  uint32_t V121CruDownRst45;         // 916  +68
  uint32_t V121IntStatus;            // 920  +72   B1：0x4DC 中断状态
  uint32_t V121SoftRst;              // 924  +76   B1：0x4E8 软复位寄存器
  uint32_t V121StrmBase;             // 928  +80   B1：0x500 码流地址
  uint32_t V121MmuPreFrDte;          // 932  +84   B2：强制复位之前 IOMMU 组的 DTE_ADDR（0x800）
  uint32_t V121MmuPreFrStatus;       // 936  +88   同上，STATUS（0x804）
  uint32_t V121MmuPreFrIntMask;      // 940  +92   同上，INT_MASK（0x81C）
  uint32_t V121MmuPreFrAutoGating;   // 944  +96   同上，AUTO_GATING（0x824）
  uint32_t V121MmuPostOnDte;         // 948  +100  B2：打开分页之后的 DTE_ADDR
  uint32_t V121MmuPostOnStatus;      // 952  +104  同上，STATUS
  uint32_t V121MmuPostOnIntMask;     // 956  +108  同上，INT_MASK
  uint32_t V121MmuPostOnAutoGating;  // 960  +112  同上，AUTO_GATING
  uint32_t V121SoftRstRead0;         // 964  +116  B3：0x4E8 ← 1 之后每 1 µs 读一次，共 10 次
  uint32_t V121SoftRstRead1;         // 968  +120
  uint32_t V121SoftRstRead2;         // 972  +124
  uint32_t V121SoftRstRead3;         // 976  +128
  uint32_t V121SoftRstRead4;         // 980  +132
  uint32_t V121SoftRstRead5;         // 984  +136
  uint32_t V121SoftRstRead6;         // 988  +140
  uint32_t V121SoftRstRead7;         // 992  +144
  uint32_t V121SoftRstRead8;         // 996  +148
  uint32_t V121SoftRstRead9;         //1000  +152
  uint32_t V121DtePreSoftRst;        //1004  +156  B4：软复位之前 IOMMU 组的 DTE_ADDR
  uint32_t V121DtePostSoftRst;       //1008  +160  B4：软复位之后 IOMMU 组的 DTE_ADDR
  uint32_t V121ForceResetPolls;      //1012  +164  B6：强制复位完成的长轮询读 DTE_ADDR 的次数
  uint32_t V121ClrCache;             //1016  +168  A5：清缓存寄存器 0xC10 的读数
  uint32_t Reserved4;                //1020 恒 0（补齐到 8 字节对齐）
  // 1024 单元 6 的 rkjpegd 段（版本 6 追加，43 个字，相对段首的偏移写在每行末）。三项 CRU 读数的时刻：取公共段之后、
  //     上电表之前；上电表之后；下电表之后、放公共段之前。单元 0～5 的探测不执行 rkjpegd 的序列，整段全 0
  uint32_t JpgdCruPreClksel98;       //1024  +0    CLKSEL_CON(98)
  uint32_t JpgdCruPreClksel99;       //1028  +4    CLKSEL_CON(99)
  uint32_t JpgdCruPreGate44;         //1032  +8    GATE_CON(44)
  uint32_t JpgdCruPreGate45;         //1036  +12   GATE_CON(45)
  uint32_t JpgdCruPreRst44;          //1040  +16   SOFTRST_CON(44)
  uint32_t JpgdCruPreRst45;          //1044  +20   SOFTRST_CON(45)
  uint32_t JpgdCruUpClksel98;        //1048  +24
  uint32_t JpgdCruUpClksel99;        //1052  +28
  uint32_t JpgdCruUpGate44;          //1056  +32
  uint32_t JpgdCruUpGate45;          //1060  +36
  uint32_t JpgdCruUpRst44;           //1064  +40
  uint32_t JpgdCruUpRst45;           //1068  +44
  uint32_t JpgdCruDownClksel98;      //1072  +48
  uint32_t JpgdCruDownClksel99;      //1076  +52
  uint32_t JpgdCruDownGate44;        //1080  +56
  uint32_t JpgdCruDownGate45;        //1084  +60
  uint32_t JpgdCruDownRst44;         //1088  +64
  uint32_t JpgdCruDownRst45;         //1092  +68
  uint32_t JpgdId;                   //1096  +72   B5：0x000 产品号（0xdb1f0005）
  uint32_t JpgdIntStatus;            //1100  +76   B5：0x004 启动、中断与状态
  uint32_t JpgdPerfCnt;              //1104  +80   B5：0x09C 本帧工作周期数
  uint32_t JpgdMmuPreFrDte;          //1108  +84   B5：强制复位之前 IOMMU 组的 DTE_ADDR（0x480）
  uint32_t JpgdMmuPreFrStatus;       //1112  +88   同上，STATUS（0x484）
  uint32_t JpgdMmuPreFrIntMask;      //1116  +92   同上，INT_MASK（0x49C）
  uint32_t JpgdMmuPreFrAutoGating;   //1120  +96   同上，AUTO_GATING（0x4A4）
  uint32_t JpgdMmuPostOnDte;         //1124  +100  打开一组分页之后的 DTE_ADDR
  uint32_t JpgdMmuPostOnStatus;      //1128  +104  同上，STATUS
  uint32_t JpgdMmuPostOnIntMask;     //1132  +108  同上，INT_MASK
  uint32_t JpgdMmuPostOnAutoGating;  //1136  +112  同上，AUTO_GATING
  uint32_t JpgdSoftRstRead0;         //1140  +116  置软复位使能之后每 1 µs 读一次 0x004，共 10 次
  uint32_t JpgdSoftRstRead1;         //1144  +120
  uint32_t JpgdSoftRstRead2;         //1148  +124
  uint32_t JpgdSoftRstRead3;         //1152  +128
  uint32_t JpgdSoftRstRead4;         //1156  +132
  uint32_t JpgdSoftRstRead5;         //1160  +136
  uint32_t JpgdSoftRstRead6;         //1164  +140
  uint32_t JpgdSoftRstRead7;         //1168  +144
  uint32_t JpgdSoftRstRead8;         //1172  +148
  uint32_t JpgdSoftRstRead9;         //1176  +152
  uint32_t JpgdDtePreSoftRst;        //1180  +156  软复位之前 IOMMU 组的 DTE_ADDR
  uint32_t JpgdDtePostSoftRst;       //1184  +160  软复位之后 IOMMU 组的 DTE_ADDR（与前一格相同说明分页没有重开）
  uint32_t JpgdMmuStatusPostSoftRst;//1188  +164  软复位之后 IOMMU 组的 STATUS（bit0 仍为 1 说明分页没有关掉）
  uint32_t JpgdForceResetPolls;      //1192  +168  B6：强制复位完成的长轮询读 DTE_ADDR 的次数
  // 1196 单元 7 的 VEPU121 段（版本 7 追加，120 个字，相对段首的偏移写在每行末）。JpeCoreMask 是本次探测选中的核；
  //     三组五项 CRU 读数的时刻：取公共段之后、取低速段之后、放低速段之后。核 n 的一段从段首 +64 + n × 104 起
  //     （Jpe[4]）；单元 0～6 的探测不执行 VEPU121 的序列，整段全 0
  uint32_t JpeCoreMask;                       //1196  +0    本次探测选中的核（Parameters\VideoJpegeCores 换算）
  uint32_t JpeCruCommonClksel98;              //1200  +4    取公共段之后 CLKSEL_CON(98)
  uint32_t JpeCruCommonGate44;                //1204  +8    取公共段之后 GATE_CON(44)
  uint32_t JpeCruCommonGate45;                //1208  +12   取公共段之后 GATE_CON(45)
  uint32_t JpeCruCommonRst44;                 //1212  +16   取公共段之后 SOFTRST_CON(44)
  uint32_t JpeCruCommonRst45;                 //1216  +20   取公共段之后 SOFTRST_CON(45)
  uint32_t JpeCruLowClksel98;                 //1220  +24   取低速段之后 CLKSEL_CON(98)
  uint32_t JpeCruLowGate44;                   //1224  +28   取低速段之后 GATE_CON(44)
  uint32_t JpeCruLowGate45;                   //1228  +32   取低速段之后 GATE_CON(45)
  uint32_t JpeCruLowRst44;                    //1232  +36   取低速段之后 SOFTRST_CON(44)
  uint32_t JpeCruLowRst45;                    //1236  +40   取低速段之后 SOFTRST_CON(45)
  uint32_t JpeCruEndClksel98;                 //1240  +44   放低速段之后 CLKSEL_CON(98)
  uint32_t JpeCruEndGate44;                   //1244  +48   放低速段之后 GATE_CON(44)
  uint32_t JpeCruEndGate45;                   //1248  +52   放低速段之后 GATE_CON(45)
  uint32_t JpeCruEndRst44;                    //1252  +56   放低速段之后 SOFTRST_CON(44)
  uint32_t JpeCruEndRst45;                    //1256  +60   放低速段之后 SOFTRST_CON(45)
  rkgpu_esc_video_probe_core Jpe[4];          //1260  +64   核 n 的一段（26 个字）从段首 +64 + n × 104 起
  // 1676 单元 8 的 RGA3 段（版本 8 追加，81 个字，相对段首的偏移写在每行末）。RgaCoreMask 是本次探测选中的核；
  //     核 n 的一段从段首 +4 + n × 160 起（Rga[2]）；单元 0～7 的探测不执行 RGA3 的序列，整段全 0
  uint32_t RgaCoreMask;                       //1676  +0    本次探测选中的核（Parameters\VideoRgaCores 换算）
  rkgpu_esc_video_probe_rga3 Rga[2];          //1680  +4    核 n 的一段（40 个字）从段首 +4 + n × 160 起
  // 2000 单元 9 的 IEP2 段（版本 9 追加，46 个字，相对段首的偏移写在每行末）。单元 0～8 的探测不执行 IEP2 的序列，
  //     整段全 0
  rkgpu_esc_video_probe_iep2 Iep2;            //2000  +0    45 个有效字 + 1 个补齐字
} rkgpu_esc_video_probe_out;     // 2184
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_video_probe_out) == 2184, "rkgpu_esc_video_probe_out is 2184 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Snap) == 32, "video_probe.Snap at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, HwId) == 308, "video_probe.HwId at 308");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Mmu) == 312, "video_probe.Mmu at 312");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved) == 352, "video_probe.Reserved at 352");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, SnapAv1) == 360, "video_probe.SnapAv1 at 360");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved2) == 564, "video_probe.Reserved2 at 564");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, SnapVenc) == 568, "video_probe.SnapVenc at 568");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, SnapVdec1) == 640, "video_probe.SnapVdec1 at 640");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved3) == 844, "video_probe.Reserved3 at 844");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121CruPreClksel98) == 848,
                      "video_probe.V121 segment at 848");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121ClrCache) == 1016,
                      "video_probe.V121ClrCache at 1016 (+168 in the segment)");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved4) == 1020,
                      "video_probe.Reserved4 at 1020");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved4) + sizeof(uint32_t) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruPreClksel98),
                      "video_probe.Reserved4 ends the VDPU121 segment and the rkjpegd segment follows at 1024");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruPreClksel98) == 1024 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdId) == 1096 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdMmuPreFrDte) == 1108 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdMmuPostOnDte) == 1124 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdSoftRstRead0) == 1140 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdDtePreSoftRst) == 1180 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdForceResetPolls) == 1192 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdForceResetPolls) + sizeof(uint32_t) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask),
                      "video_probe.rkjpegd segment: start 1024, b5 at +72 (1096), the iommu rows at +84 and +100, "
                      "the ten soft-reset reads at +116, dte at +156, force reset polls at +168 (1192), the "
                      "VEPU121 segment at 1196");
RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_SNAP_VDEC1_REGS == 17u, "video_probe.SnapVdec1 rows are 17 words");
RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_V121_WORDS == 43u &&
                      RKGPU_VID_PROBE_V121_WORDS * sizeof(uint32_t) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Reserved4) -
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, V121CruPreClksel98),
                      "video_probe.VDPU121 segment is 43 words");
RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_JPGD_WORDS == 43u &&
                      RKGPU_VID_PROBE_JPGD_WORDS * sizeof(uint32_t) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask) -
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpgdCruPreClksel98),
                      "video_probe.rkjpegd segment is 43 words");

// VEPU121 段（单元 7）：段首 16 项（掩码 + 三组五项 CRU 读数）在 1196，四个核各 26 项从 1260 起；整结构 1676
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask) == 1196 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCruCommonClksel98) == 1200 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCruEndRst45) == 1256 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Jpe) == 1260,
                      "video_probe.VEPU121 segment: mask at 1196, the three CRU groups at 1200..1256, the four "
                      "core blocks at 1260");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, CruDownClksel98) == 20 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, IntStatus) == 40 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, MmuPreDte) == 52 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, MmuOnDte) == 68 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, ForceResetPolls) == 84 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, DtePreRst) == 88 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_core, ClrCache) == 100,
                      "video_probe.VEPU121 core block: cru rows at +0/+20, b1 at +40, the iommu rows at +52 and "
                      "+68, force reset polls at +84, dte at +88, clr cache at +100");
RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_JPEGE_HEADER == 16u && RKGPU_VID_PROBE_JPEGE_CRU == 5u &&
                      RKGPU_VID_PROBE_JPEGE_HEADER + RKGPU_VID_PROBE_JPEGE_CORES * RKGPU_VID_PROBE_JPEGE_CORE_WORDS ==
                      RKGPU_VID_PROBE_JPEGE_WORDS &&
                      RKGPU_VID_PROBE_JPEGE_WORDS * sizeof(uint32_t) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask) -
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, JpeCoreMask),
                      "video_probe.VEPU121 segment is 120 words (16 header + 4 x 26) = 480 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_JPEGE_WORDS * sizeof(uint32_t) == 480u &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Jpe) +
                      RKGPU_VID_PROBE_JPEGE_CORES * sizeof(rkgpu_esc_video_probe_core) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask),
                      "video_probe.VEPU121 core blocks end where the RGA3 segment starts");

// RGA3 段（单元 8）：段首 1 项（掩码）在 1676，两个核各 40 项从 1680 起；段末是 IEP2 段的段首 2000
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask) == 1676 &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Rga) == 1680,
                      "video_probe.RGA3 segment: mask at 1676, the two core blocks at 1680");
RKGPU_W_STATIC_ASSERT(RKGPU_VID_PROBE_RGA3_WORDS == 81u && RKGPU_VID_PROBE_RGA3_HEADER == 1u &&
                      RKGPU_VID_PROBE_RGA3_HEADER + RKGPU_VID_PROBE_RGA3_CORES * RKGPU_VID_PROBE_RGA3_CORE_WORDS ==
                      RKGPU_VID_PROBE_RGA3_WORDS &&
                      RKGPU_VID_PROBE_RGA3_WORDS * sizeof(uint32_t) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) -
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, RgaCoreMask),
                      "video_probe.RGA3 segment is 81 words (1 header + 2 x 40) = 324 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Rga) +
                      RKGPU_VID_PROBE_RGA3_CORES * sizeof(rkgpu_esc_video_probe_rga3) ==
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2),
                      "video_probe.RGA3 core blocks end where the IEP2 segment starts");

// IEP2 段（单元 9）：段首在 2000，46 个字，段末是整结构的末尾 2184
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) == 2000 &&
                      RKGPU_VID_PROBE_IEP2_WORDS * sizeof(uint32_t) ==
                      sizeof(rkgpu_esc_video_probe_out) - RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) &&
                      RKGPU_W_OFFSETOF(rkgpu_esc_video_probe_out, Iep2) +
                      sizeof(rkgpu_esc_video_probe_iep2) == sizeof(rkgpu_esc_video_probe_out),
                      "video_probe.IEP2 segment sits at 2000, is 46 words and fills the struct to 2184");

// =====================================================================================================================
// 16e. Escape 0xE08 VIDEO_STATE 的输出布局。公开级、只读，入参 0 字节。
//      不读写任何视频寄存器：字段都是驱动已经记在 GPU_VIDEO 里的数，视频关闭、窗口没有映射时也可以调用。
//      节点数与 DRIVERCAPS、PHYSICALADAPTERCAPS 同一个来源（RkgVidNodes）。作业计数字段的名字与日志行
//      "vdec: jobs:" 的词相同，计数从驱动加载起累计，本码不清零。
//      版本 2 在末尾追加 AV1 段（引擎 1，节点 2）：已有字段的偏移不变，旧驱动（版本 1，64 字节）的前 64 字节
//      仍按同一布局解释。
//      版本 3 在末尾追加编码段（引擎 2 / 编码核 0 / VEPU580）：已有字段的偏移不变，版本 1 的前 64 字节与版本 2
//      的前 104 字节仍按同一布局解释。
//      版本 4 在末尾追加在途作业段：三个视频引擎各自的节点序与"已受理而未完成"的作业数的最大值（取证用：系统一次
//      交给一个视频节点几个作业）。最大值在启动设备时清零，此后只增不减。
//      版本 5 在末尾追加 VDPU121 段与 rkjpegd 段：每段 12 个字段（十项计数加节点序与在途作业数的最大值），与 AV1
//      段、编码段和在途作业段同一口径。这两个引擎还没有作业路径时驱动按"没有运行过"整段写 0。
//      版本 6 在末尾追加两个第二引擎段与两个节点段：Vd1 是 vdec1（节点 1 的第二引擎）、Ve1 是编码核 1（编码节点的
//      第二引擎），各 12 个字段，与编码段同一口径；DecMc 是节点 1、EncMc 是编码节点的四项两核调度计数。第二引擎
//      不在它主引擎那一节点的引擎集合里（启动设备建表时没有在运行）时，对应的一段整段写 0。
//      版本 7 在末尾追加运行时电源的开关、组件数与按组件的一段：段序等于组件序，没有的组件整段写 0；视频开关
//      VideoRtpm 为 0 时四项为 0，段 0 在开关 GpuRtpm 不为 0 时取整个 GPU 运行时电源的读数（不取锁），其余段为 0。
//      版本 8 在末尾追加 VEPU121（JPEG 编码）四个核的四段：每段 12 个字段，与 VDPU121 段和 rkjpegd 段同一口径。
//      段号按核号（Jpe0～Jpe3 对应核 0～3），不按节点序，判读时段号就是核号；本核节点的节点序写在 Jpe<n>Node 里。
//      某核没有运行过时整段写 0。
//      版本 9 在末尾追加 RGA3（二维加速）两核的两段与节点的两核调度段：Rg0、Rg1 两段各 12 个字段，与 VEPU121 的
//      四段同一口径，段号按核号（Rg0、Rg1 对应核 0、1），本核节点的节点序写在 Rg<n>Node 里；RgMc 是 "RGA3" 节点
//      的四项两核调度计数，与 DecMc、EncMc 两段同一口径。核 1 不在 "RGA3" 节点的引擎集合里时 Rg1 段整段写 0，
//      节点不是两引擎节点时 RgMc 段四项写 0；核 0 没有运行过时 Rg0 段整段写 0。
//      版本 10 在末尾追加 IEP2（去隔行）一段：12 个字段，与 VDPU121 段、rkjpegd 段同一口径（十项计数加节点序
//      与在途作业数的最大值，Last 是最近一次判过的状态读数原值）。IEP2 是 "IEP2" 视频处理节点的主引擎（引擎号
//      RKG_VID_ENGINE_IEP2），没有第二引擎；它没有运行过时整段写 0，上电而没有作业时只有 IepNode 非 0。
// =====================================================================================================================

#define RKGPU_VIDEO_STATE_VERSION    10u
#define RKGPU_VIDEO_STATE_VERSION_9  9u   // 出参容量只够版本 9 时驱动回的版本号（见 §16e.2）
#define RKGPU_VIDEO_STATE_VERSION_8  8u   // 出参容量只够版本 8 时驱动回的版本号（见 §16e.2）
#define RKGPU_VIDEO_STATE_VERSION_7  7u   // 出参容量只够版本 7 时驱动回的版本号（见 §16e.2）
#define RKGPU_VIDEO_STATE_VERSION_6  6u   // 出参容量只够版本 6 时驱动回的版本号（见 §16e.2）
#define RKGPU_VIDEO_STATE_VERSION_5  5u   // 出参容量只够版本 5 时驱动回的版本号（见 §16e.2）
#define RKGPU_VIDEO_STATE_VERSION_4  4u   // 出参容量只够版本 4 时驱动回的版本号（见 §16e.2）
#define RKGPU_VIDEO_STATE_VERSION_3  3u   // 出参容量只够版本 3 时驱动回的版本号（见 §16e.2）

// 各版本的出参长度。读者按自己认识的版本取前缀：gpudiag 的 state 按版本解 64、104、144、168、264、392、1048、
//   1240、1352 或 1400 字节，旧驱动回的短包照旧读得出来。分发层按码表的最小出参（版本 3 的长度）核一次，因此只按版本 1、2 的
//   长度发请求的调用方会被拒绝（信封返回 STATUS_INVALID_PARAMETER，不作部分填写；只有 0xE0A 的出参太小回
//   STATUS_BUFFER_TOO_SMALL）。按版本 3、4、5、6、7、8、9 的长度发请求的调用方照收：驱动只写该版本的前缀，Size 与
//   Version 报 144 与 3、168 与 4、264 与 5、392 与 6、1048 与 7、1240 与 8、1352 与 9（§16e.2）。
#define RKGPU_VIDEO_STATE_SIZE_V1  64u    // 版本 1：只有 vdec0 段
#define RKGPU_VIDEO_STATE_SIZE_V2  104u   // 版本 2：vdec0 段 + AV1 段
#define RKGPU_VIDEO_STATE_SIZE_V3  144u   // 版本 3：再加编码段（码表的最小出参）
#define RKGPU_VIDEO_STATE_SIZE_V4  168u   // 版本 4：再加在途作业段
#define RKGPU_VIDEO_STATE_SIZE_V5  264u   // 版本 5：再加 VDPU121 段与 rkjpegd 段
#define RKGPU_VIDEO_STATE_SIZE_V6  392u   // 版本 6：再加两个第二引擎段与两个节点段
#define RKGPU_VIDEO_STATE_SIZE_V7  1048u  // 版本 7：再加运行时电源的四项与 16 段
#define RKGPU_VIDEO_STATE_SIZE_V8  1240u  // 版本 8：再加 VEPU121 四核的四段（每段 12 个字段）
#define RKGPU_VIDEO_STATE_SIZE_V9  1352u  // 版本 9：再加 RGA3 两核的两段（每段 12 个字段）与节点段（4 个字段）
#define RKGPU_VIDEO_STATE_SIZE_V10 1400u  // 版本 10：再加 IEP2 段（12 个字段）
#define RKGPU_VIDEO_STATE_RTPM_COMPS 16u  // 运行时电源的段数（驱动 RKG_VID_RTPM_COMP_MAX）

// 运行时电源的一段（版本 7 追加，段序等于组件序）：十项与驱动 GPU_VIDEO.Rtpm.Comp[] 的对应字段同义；段 0 在
//   开关 GpuRtpm 不为 0 时取 GPU_DEVICE.GpuRtpm 的对应字段，Refused 为各动作之和。见 §16e 的运行时电源段注释。
#pragma pack(push, 8)
typedef struct rkgpu_video_state_rtpm_seg {
  uint32_t          Node;              //  0 这个组件的节点序
  uint32_t          FState;            //  4 当前 F 状态：0 = F0，1 = F1
  uint32_t          ToF1;              //  8 成功切到 F1 的次数
  uint32_t          ToF0;              // 12 成功切回 F0 的次数
  uint32_t          Refused;           // 16 切换被拒或跳过的次数（忙、复位待处理、整卡复位、停止中）
  uint32_t          ArrivedInF1;       // 20 节点处于 F1 时到达的提交数（驱动自己把节点带回 F0 的那一支）
  uint32_t          Fail;              // 24 下电或上电失败的单元数
  uint32_t          LastDownUs;        // 28 最近一次节点下电的耗时（µs）
  uint32_t          LastUpUs;          // 32 最近一次节点上电的耗时（µs）
  uint32_t          MaxUpUs;           // 36 历次节点上电的最大耗时（µs）
} rkgpu_video_state_rtpm_seg;         // 40
#pragma pack(pop)

#pragma pack(push, 8)
typedef struct rkgpu_video_state {
  uint32_t          Size;              //  0 sizeof(rkgpu_video_state)
  uint32_t          Version;           //  4 RKGPU_VIDEO_STATE_VERSION
  uint32_t          Nodes;             //  8 节点数（1 或 2；启动设备之前为 1）
  uint32_t          VideoEnable;       // 12 生效值：1 = 这一次要上电，0 = 不上电
  uint32_t          Running;           // 16 1 = vdec0 可接作业（开关开、未失效且有节点；按需上电下当前未上电也为 1；真实上电状态读 0xE11）
  uint32_t          Submit;            // 20 进入提交的次数
  uint32_t          Ok;                // 24 通过校验并进入队列的次数
  uint32_t          Start;             // 28 启动作业的次数
  uint32_t          Done;              // 32 上报完成的次数
  uint32_t          Fail;              // 36 有错误位或硬件超时的次数
  uint32_t          Timeout;           // 40 超时的作业数
  uint32_t          Reject;            // 44 校验拒绝的合计
  uint32_t          Nostart;           // 48 拒绝启动的合计
  uint32_t          Queued;            // 52 队列里的作业数
  uint32_t          Preempt;           // 56 应答抢占的次数
  uint32_t          Last;              // 60 最近一次判过的 0x380 读数
  // AV1 段（版本 2 追加，引擎 1 / 节点 2 / VDPU981）：计数与上面的 vdec0 段同义；Reset 是引擎 1 开始过的复位
  //   次数，Fault 是页错误上报的次数，Av1Last 是最近一次判过的作业所依据的 swreg1 读数（认领位与错误位，不清零；
  //   没有未完成作业时到达的中断不改它）。
  uint32_t          Av1Submit;         // 64 进入引擎 1 的提交数
  uint32_t          Av1Ok;             // 68 通过校验并进入队列的次数
  uint32_t          Av1Start;          // 72 启动作业的次数
  uint32_t          Av1Done;           // 76 上报完成的次数
  uint32_t          Av1Fail;           // 80 有错误位或硬件超时的次数
  uint32_t          Av1Timeout;        // 84 超时的作业数
  uint32_t          Av1Reset;          // 88 引擎 1 开始过的复位次数
  uint32_t          Av1Reject;         // 92 校验拒绝的合计
  uint32_t          Av1Fault;          // 96 页错误上报的次数
  uint32_t          Av1Last;           // 100 最近一次判过的 swreg1 读数
  // 编码段（版本 3 追加，引擎 2 / 编码核 0 / VEPU580 / 节点由节点表给出）：计数与上面的解码段同义，Reset 是引擎 2
  //   开始过的复位次数，Fault 是页错误上报的次数，EncLast 是最近一次判过的作业所依据的 0x02C 读数（原值，不给位名）。
  //   "编码没有运行过"（本次加载期间编码上电链一次也没有完成，编码单元的 UpCount 为 0）时这十个字段全写 0，
  //   连 VidLastStatus 里的上一次读数也不给：编码没有运行过，读数与计数都没有意义。
  uint32_t          EncSubmit;         // 104 进入引擎 2 的提交数
  uint32_t          EncOk;             // 108 通过校验并进入队列的次数
  uint32_t          EncStart;          // 112 启动作业的次数
  uint32_t          EncDone;           // 116 上报完成的次数
  uint32_t          EncFail;           // 120 有错误位或硬件超时的次数
  uint32_t          EncTimeout;        // 124 超时的作业数
  uint32_t          EncReset;          // 128 引擎 2 开始过的复位次数
  uint32_t          EncReject;         // 132 校验拒绝的合计（64 位求和之后饱和到 32 位）
  uint32_t          EncFault;          // 136 页错误上报的次数
  uint32_t          EncLast;           // 140 最近一次判过的 0x02C 读数
  // 在途作业段（版本 4 追加）：每个视频引擎一对字段。Node 是这个引擎报告完成的节点序（节点表给出；0 = 这次启动
  //   设备没有为它报节点）。InflightMax 是它"已受理而未完成"的作业数（提交入队时加一，完成、失败或被清队列时减一，
  //   正在执行的那一个也算在内）出现过的最大值，启动设备时清零，此后只增不减。
  uint32_t          VdecNode;          // 144 引擎 0（vdec0）的节点序
  uint32_t          VdecInflightMax;   // 148 引擎 0 在途作业数的最大值
  uint32_t          Av1Node;           // 152 引擎 1（AV1）的节点序
  uint32_t          Av1InflightMax;    // 156 引擎 1 在途作业数的最大值
  uint32_t          EncNode;           // 160 引擎 2（编码核 0）的节点序
  uint32_t          EncInflightMax;    // 164 引擎 2 在途作业数的最大值
  // VDPU121 段（版本 5 追加，单元 4，MPEG-1/2、MPEG-4、H.263、VP8 解码）：前十个字段与编码段同义（Reset 是这个引擎
  //   开始过的复位次数，Fault 是页错误上报的次数，LegLast 是最近一次判过的作业所依据的状态读数，原值），LegNode 与
  //   LegInflightMax 与在途作业段同义（Node 为 0 = 这次启动设备没有为它报节点）。这个引擎没有运行过时整段写 0。
  uint32_t          LegSubmit;         // 168 进入 VDPU121 引擎的提交数
  uint32_t          LegOk;             // 172 通过校验并进入队列的次数
  uint32_t          LegStart;          // 176 启动作业的次数
  uint32_t          LegDone;           // 180 上报完成的次数
  uint32_t          LegFail;           // 184 有错误位或硬件超时的次数
  uint32_t          LegTimeout;        // 188 超时的作业数
  uint32_t          LegReset;          // 192 开始过的复位次数
  uint32_t          LegReject;         // 196 校验拒绝的合计
  uint32_t          LegFault;          // 200 页错误上报的次数
  uint32_t          LegLast;           // 204 最近一次判过的状态读数
  uint32_t          LegNode;           // 208 节点序（0 = 没有为它报节点）
  uint32_t          LegInflightMax;    // 212 在途作业数的最大值
  // rkjpegd 段（版本 5 追加，单元 5，JPEG 解码）：十二个字段与上面的 VDPU121 段同义。
  uint32_t          JpgSubmit;         // 216 进入 rkjpegd 引擎的提交数
  uint32_t          JpgOk;             // 220 通过校验并进入队列的次数
  uint32_t          JpgStart;          // 224 启动作业的次数
  uint32_t          JpgDone;           // 228 上报完成的次数
  uint32_t          JpgFail;           // 232 有错误位或硬件超时的次数
  uint32_t          JpgTimeout;        // 236 超时的作业数
  uint32_t          JpgReset;          // 240 开始过的复位次数
  uint32_t          JpgReject;         // 244 校验拒绝的合计
  uint32_t          JpgFault;          // 248 页错误上报的次数
  uint32_t          JpgLast;           // 252 最近一次判过的状态读数
  uint32_t          JpgNode;           // 256 节点序（0 = 没有为它报节点）
  uint32_t          JpgInflightMax;    // 260 在途作业数的最大值
  // vdec1 段（版本 6 追加，节点 1 的第二引擎，VDPU381 的第二个解码核）：十二个字段与上面的 VDPU121 段同义。第二引擎
  //   不在节点 1 的引擎集合里（VideoDec1 为 0，或启动设备建表时它没有在运行）时整段写 0；Vd1Node 是它主引擎（vdec0）
  //   的节点序。
  uint32_t          Vd1Submit;         // 264 进入 vdec1 引擎的提交数
  uint32_t          Vd1Ok;             // 268 通过校验并进入队列的次数
  uint32_t          Vd1Start;          // 272 启动作业的次数
  uint32_t          Vd1Done;           // 276 上报完成的次数
  uint32_t          Vd1Fail;           // 280 有错误位或硬件超时的次数
  uint32_t          Vd1Timeout;        // 284 超时的作业数
  uint32_t          Vd1Reset;          // 288 开始过的复位次数
  uint32_t          Vd1Reject;         // 292 校验拒绝的合计（64 位求和之后饱和到 32 位）
  uint32_t          Vd1Fault;          // 296 页错误上报的次数
  uint32_t          Vd1Last;           // 300 最近一次判过的状态读数
  uint32_t          Vd1Node;           // 304 节点序（0 = 没有为它报节点）
  uint32_t          Vd1InflightMax;    // 308 在途作业数的最大值
  // 编码核 1 段（版本 6 追加，编码节点的第二引擎）：十二个字段与上面的 vdec1 段同义。第二引擎不在编码节点的引擎集合里
  //   （VideoEnc1 为 0，或启动设备建表时它没有在运行）时整段写 0；Ve1Node 是它主引擎（编码核 0）的节点序。
  uint32_t          Ve1Submit;         // 312 进入编码核 1 引擎的提交数
  uint32_t          Ve1Ok;             // 316 通过校验并进入队列的次数
  uint32_t          Ve1Start;          // 320 启动作业的次数
  uint32_t          Ve1Done;           // 324 上报完成的次数
  uint32_t          Ve1Fail;           // 328 有错误位或硬件超时的次数
  uint32_t          Ve1Timeout;        // 332 超时的作业数
  uint32_t          Ve1Reset;          // 336 开始过的复位次数
  uint32_t          Ve1Reject;         // 340 校验拒绝的合计（64 位求和之后饱和到 32 位）
  uint32_t          Ve1Fault;          // 344 页错误上报的次数
  uint32_t          Ve1Last;           // 348 最近一次判过的 0x02C 读数
  uint32_t          Ve1Node;           // 352 节点序（0 = 没有为它报节点）
  uint32_t          Ve1InflightMax;    // 356 在途作业数的最大值
  // 节点 1 的两核调度段（版本 6 追加）：节点的四项诊断计数（video.h 的 RKG_VID_MC_NODE.Cnt）。节点 1 不是两引擎节点
  //   （引擎集合只有 vdec0）时四项全写 0。NodeInflightMax 是节点未上报的在途作业数出现过的最大值，PairStart 是
  //   "另一引擎正在执行时启动"的次数，OrderHeld 是暂存次数，OrderHeldMax 是暂存数的最大值。
  uint32_t          DecMcNodeInflightMax;  // 360 节点在途作业数的最大值
  uint32_t          DecMcPairStart;        // 364 两个引擎同时执行作业时的启动次数
  uint32_t          DecMcOrderHeld;        // 368 暂存次数
  uint32_t          DecMcOrderHeldMax;     // 372 暂存数的最大值
  // 编码节点的两核调度段（版本 6 追加）：四个字段与上面的节点 1 段同义。编码节点不是两引擎节点时四项全写 0。
  uint32_t          EncMcNodeInflightMax;  // 376 节点在途作业数的最大值
  uint32_t          EncMcPairStart;        // 380 两个引擎同时执行作业时的启动次数
  uint32_t          EncMcOrderHeld;        // 384 暂存次数
  uint32_t          EncMcOrderHeldMax;     // 388 暂存数的最大值
  // 运行时电源段（版本 7 追加）：开关 Parameters\VideoRtpm 的取值、建出的组件数、控制请求记下的电源管理状态与驱动
  //   自管的空闲时长，其后每个组件一段（段序等于组件序）。组件数含组件 0（节点 0，只有 F0；GpuRtpm 为 1 时对系统
  //   报两个 F 状态）；没有的组件整段为 0。视频开关 VideoRtpm 为 0 时四项为 0；段 0 在开关 GpuRtpm 不为 0 时取整个
  //   GPU 运行时电源的读数（不取锁），其余段为 0。计数由驱动的运行时电源一段按组件累加，本出参只拷当时的值
  uint32_t          RtpmMode;          // 392 开关取值：0 不做、1 WDDM 电源组件、2 驱动自管
  uint32_t          RtpmComps;         // 396 建出的组件数（含组件 0）；开关为 2 时也照建
  uint32_t          RtpmPmState;       // 400 电源管理状态：0 未收到、1 准备启动、2 已启动、3 已停止
  uint32_t          RtpmIdleMs;        // 404 驱动自管的空闲时长（开关为 2 时 100），否则 0
  rkgpu_video_state_rtpm_seg RtpmSeg[RKGPU_VIDEO_STATE_RTPM_COMPS];   // 408 组件 k 的一段，每段 40 字节
  // VEPU121 核 n 段（版本 8 追加，核 n 的引擎号是 RKG_VID_ENGINE_JPEGE0 + n）：十二个字段与上面的 VDPU121 段同义
  //   （前十个是计数与最近一次判过的状态读数，Reset 是这个引擎开始过的复位次数，Fault 是页错误上报的次数，Last 是
  //   最近一次判过的作业所依据的状态读数，原值），Jpe<n>Node 与 Jpe<n>InflightMax 与在途作业段同义（Node 为
  //   0 = 这次启动设备没有为它报节点）。段号按核号、不按节点序：判读时段号就是核号，核的节点序写在 Jpe<n>Node 里。
  //   这一核没有运行过时整段写 0；上电而没有作业时只有 Jpe<n>Node 非 0。
  uint32_t          Jpe0Submit;        // 1048 进入核 0 引擎的提交数
  uint32_t          Jpe0Ok;            // 1052 通过校验并进入队列的次数
  uint32_t          Jpe0Start;         // 1056 启动作业的次数
  uint32_t          Jpe0Done;          // 1060 上报完成的次数
  uint32_t          Jpe0Fail;          // 1064 有错误位或硬件超时的次数
  uint32_t          Jpe0Timeout;       // 1068 超时的作业数
  uint32_t          Jpe0Reset;         // 1072 开始过的复位次数
  uint32_t          Jpe0Reject;        // 1076 校验拒绝的合计
  uint32_t          Jpe0Fault;         // 1080 页错误上报的次数
  uint32_t          Jpe0Last;          // 1084 最近一次判过的状态读数
  uint32_t          Jpe0Node;          // 1088 核 0 的节点序（0 = 没有为它报节点）
  uint32_t          Jpe0InflightMax;   // 1092 核 0 在途作业数的最大值
  uint32_t          Jpe1Submit;        // 1096 进入核 1 引擎的提交数
  uint32_t          Jpe1Ok;            // 1100 通过校验并进入队列的次数
  uint32_t          Jpe1Start;         // 1104 启动作业的次数
  uint32_t          Jpe1Done;          // 1108 上报完成的次数
  uint32_t          Jpe1Fail;          // 1112 有错误位或硬件超时的次数
  uint32_t          Jpe1Timeout;       // 1116 超时的作业数
  uint32_t          Jpe1Reset;         // 1120 开始过的复位次数
  uint32_t          Jpe1Reject;        // 1124 校验拒绝的合计
  uint32_t          Jpe1Fault;         // 1128 页错误上报的次数
  uint32_t          Jpe1Last;          // 1132 最近一次判过的状态读数
  uint32_t          Jpe1Node;          // 1136 核 1 的节点序（0 = 没有为它报节点）
  uint32_t          Jpe1InflightMax;   // 1140 核 1 在途作业数的最大值
  uint32_t          Jpe2Submit;        // 1144 进入核 2 引擎的提交数
  uint32_t          Jpe2Ok;            // 1148 通过校验并进入队列的次数
  uint32_t          Jpe2Start;         // 1152 启动作业的次数
  uint32_t          Jpe2Done;          // 1156 上报完成的次数
  uint32_t          Jpe2Fail;          // 1160 有错误位或硬件超时的次数
  uint32_t          Jpe2Timeout;       // 1164 超时的作业数
  uint32_t          Jpe2Reset;         // 1168 开始过的复位次数
  uint32_t          Jpe2Reject;        // 1172 校验拒绝的合计
  uint32_t          Jpe2Fault;         // 1176 页错误上报的次数
  uint32_t          Jpe2Last;          // 1180 最近一次判过的状态读数
  uint32_t          Jpe2Node;          // 1184 核 2 的节点序（0 = 没有为它报节点）
  uint32_t          Jpe2InflightMax;   // 1188 核 2 在途作业数的最大值
  uint32_t          Jpe3Submit;        // 1192 进入核 3 引擎的提交数
  uint32_t          Jpe3Ok;            // 1196 通过校验并进入队列的次数
  uint32_t          Jpe3Start;         // 1200 启动作业的次数
  uint32_t          Jpe3Done;          // 1204 上报完成的次数
  uint32_t          Jpe3Fail;          // 1208 有错误位或硬件超时的次数
  uint32_t          Jpe3Timeout;       // 1212 超时的作业数
  uint32_t          Jpe3Reset;         // 1216 开始过的复位次数
  uint32_t          Jpe3Reject;        // 1220 校验拒绝的合计
  uint32_t          Jpe3Fault;         // 1224 页错误上报的次数
  uint32_t          Jpe3Last;          // 1228 最近一次判过的状态读数
  uint32_t          Jpe3Node;          // 1232 核 3 的节点序（0 = 没有为它报节点）
  uint32_t          Jpe3InflightMax;   // 1236 核 3 在途作业数的最大值
  // RGA3 核 0 段（版本 9 追加，核 0 的引擎号是 RKG_VID_ENGINE_RGA3_0）：十二个字段与 VEPU121 的四段同一口径
  //   （前十个是计数与最近一次判过的状态读数，Reset 是这个引擎开始过的复位次数，Fault 是页错误上报的次数，Last 是
  //   最近一次判过的作业所依据的 INT_RAW 读数，原值），Rg0Node 与 Rg0InflightMax 与在途作业段同义（Node 为
  //   0 = 这次启动设备没有为它报节点）。段号按核号、不按节点序：判读时段号就是核号，核的节点序写在 Rg<n>Node 里。
  //   核 0 没有运行过时整段写 0；上电而没有作业时只有 Rg0Node 非 0。
  uint32_t          Rg0Submit;         // 1240 进入核 0 引擎的提交数
  uint32_t          Rg0Ok;             // 1244 通过校验并进入队列的次数
  uint32_t          Rg0Start;          // 1248 启动作业的次数
  uint32_t          Rg0Done;           // 1252 上报完成的次数
  uint32_t          Rg0Fail;           // 1256 有错误位或硬件超时的次数
  uint32_t          Rg0Timeout;        // 1260 超时的作业数
  uint32_t          Rg0Reset;          // 1264 开始过的复位次数
  uint32_t          Rg0Reject;         // 1268 校验拒绝的合计
  uint32_t          Rg0Fault;          // 1272 页错误上报的次数
  uint32_t          Rg0Last;           // 1276 最近一次判过的状态读数
  uint32_t          Rg0Node;           // 1280 核 0 的节点序（0 = 没有为它报节点）
  uint32_t          Rg0InflightMax;    // 1284 核 0 在途作业数的最大值
  // RGA3 核 1 段（版本 9 追加，核 1 的引擎号是 RKG_VID_ENGINE_RGA3_1）：十二个字段与核 0 段同一口径。核 1 是
  //   "RGA3" 节点的第二引擎，不在节点的引擎集合里（VideoRgaCores 只选核 0，或启动设备建表时它没有在运行）时整段写 0。
  uint32_t          Rg1Submit;         // 1288 进入核 1 引擎的提交数
  uint32_t          Rg1Ok;             // 1292 通过校验并进入队列的次数
  uint32_t          Rg1Start;          // 1296 启动作业的次数
  uint32_t          Rg1Done;           // 1300 上报完成的次数
  uint32_t          Rg1Fail;           // 1304 有错误位或硬件超时的次数
  uint32_t          Rg1Timeout;        // 1308 超时的作业数
  uint32_t          Rg1Reset;          // 1312 开始过的复位次数
  uint32_t          Rg1Reject;         // 1316 校验拒绝的合计
  uint32_t          Rg1Fault;          // 1320 页错误上报的次数
  uint32_t          Rg1Last;           // 1324 最近一次判过的状态读数
  uint32_t          Rg1Node;           // 1328 核 1 的节点序（0 = 没有为它报节点）
  uint32_t          Rg1InflightMax;    // 1332 核 1 在途作业数的最大值
  // "RGA3" 节点的两核调度段（版本 9 追加）：四个字段与节点 1、编码节点的两段同义。节点不是两引擎节点（核 1 不在
  //   引擎集合里）时四项全写 0。
  uint32_t          RgMcNodeInflightMax;  // 1336 节点在途作业数的最大值
  uint32_t          RgMcPairStart;        // 1340 两个引擎同时执行作业时的启动次数
  uint32_t          RgMcOrderHeld;        // 1344 暂存次数
  uint32_t          RgMcOrderHeldMax;     // 1348 暂存数的最大值
  // IEP2 段（版本 10 追加，引擎号 RKG_VID_ENGINE_IEP2，节点名 "IEP2"）：十二个字段与 VDPU121 段、rkjpegd 段同一
  //   口径（前十个是计数与最近一次判过的状态读数，Reset 是这个引擎开始过的复位次数，Fault 是页错误上报的次数，
  //   Last 是最近一次判过的作业所依据的 INT_RAW 读数原值），IepNode 与 IepInflightMax 与在途作业段同义（Node 为
  //   0 = 这次启动设备没有为它报节点）。IEP2 没有第二引擎。它没有运行过时整段写 0；上电而没有作业时只有 IepNode
  //   非 0（gpudiag 据此打印 iep2 一项）。
  uint32_t          IepSubmit;         // 1352 进入 IEP2 引擎的提交数
  uint32_t          IepOk;             // 1356 通过校验并进入队列的次数
  uint32_t          IepStart;          // 1360 启动作业的次数
  uint32_t          IepDone;           // 1364 上报完成的次数
  uint32_t          IepFail;           // 1368 有错误位或硬件超时的次数
  uint32_t          IepTimeout;        // 1372 超时的作业数
  uint32_t          IepReset;          // 1376 开始过的复位次数
  uint32_t          IepReject;         // 1380 校验拒绝的合计
  uint32_t          IepFault;          // 1384 页错误上报的次数
  uint32_t          IepLast;           // 1388 最近一次判过的状态读数
  uint32_t          IepNode;           // 1392 IEP2 的节点序（0 = 没有为它报节点）
  uint32_t          IepInflightMax;    // 1396 IEP2 在途作业数的最大值
} rkgpu_video_state;                   // 1400
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_state_rtpm_seg) == 40, "rkgpu_video_state_rtpm_seg is 40 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_state) == RKGPU_VIDEO_STATE_SIZE_V10,
                      "rkgpu_video_state is 1400 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_VIDEO_STATE_SIZE_V1 == 64u && RKGPU_VIDEO_STATE_SIZE_V2 == 104u &&
                      RKGPU_VIDEO_STATE_SIZE_V3 == 144u && RKGPU_VIDEO_STATE_SIZE_V4 == 168u &&
                      RKGPU_VIDEO_STATE_SIZE_V5 == 264u && RKGPU_VIDEO_STATE_SIZE_V6 == 392u &&
                      RKGPU_VIDEO_STATE_SIZE_V7 == 1048u && RKGPU_VIDEO_STATE_SIZE_V8 == 1240u &&
                      RKGPU_VIDEO_STATE_SIZE_V9 == 1352u && RKGPU_VIDEO_STATE_SIZE_V10 == 1400u,
                      "the version 1 to 10 prefixes keep their lengths");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, LegSubmit) == RKGPU_VIDEO_STATE_SIZE_V4,
                      "the VDPU121 segment starts where version 4 ends");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, LegLast) == 204, "video_state.LegLast at 204");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, LegNode) == 208, "video_state.LegNode at 208");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, LegInflightMax) == 212, "video_state.LegInflightMax at 212");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, JpgSubmit) == 216, "video_state.JpgSubmit at 216");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, JpgLast) == 252, "video_state.JpgLast at 252");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, JpgNode) == 256, "video_state.JpgNode at 256");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, JpgInflightMax) == 260, "video_state.JpgInflightMax at 260");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Submit) == RKGPU_VIDEO_STATE_SIZE_V5,
                      "the vdec1 segment starts where version 5 ends");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1Node) == 304, "video_state.Vd1Node at 304");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Vd1InflightMax) == 308, "video_state.Vd1InflightMax at 308");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Submit) == 312, "video_state.Ve1Submit at 312");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1Node) == 352, "video_state.Ve1Node at 352");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Ve1InflightMax) == 356, "video_state.Ve1InflightMax at 356");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcNodeInflightMax) == 360,
                      "video_state.DecMcNodeInflightMax at 360");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcPairStart) == 364, "video_state.DecMcPairStart at 364");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcOrderHeld) == 368, "video_state.DecMcOrderHeld at 368");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, DecMcOrderHeldMax) == 372,
                      "video_state.DecMcOrderHeldMax at 372");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcNodeInflightMax) == 376,
                      "video_state.EncMcNodeInflightMax at 376");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcPairStart) == 380, "video_state.EncMcPairStart at 380");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcOrderHeld) == 384, "video_state.EncMcOrderHeld at 384");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncMcOrderHeldMax) == 388,
                      "video_state.EncMcOrderHeldMax at 388");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) +
                      RKGPU_VIDEO_STATE_RTPM_COMPS * sizeof(rkgpu_video_state_rtpm_seg) ==
                      RKGPU_VIDEO_STATE_SIZE_V7,
                      "video_state.RtpmSeg ends the version 7 prefix (version 8 appends the four VEPU121 segments)");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmMode) == RKGPU_VIDEO_STATE_SIZE_V6 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmComps) == 396 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmPmState) == 400 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmIdleMs) == 404 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) == 408,
                      "the runtime power header starts where version 6 ends");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state_rtpm_seg, Node) == 0 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state_rtpm_seg, MaxUpUs) == 36 &&
                      sizeof(rkgpu_video_state_rtpm_seg) == 40 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) + 40u + 0u == 448u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RtpmSeg) + 15u * 40u + 36u == 1044u,
                      "runtime power segment k starts at 408 + 40k; the last field is at 1044");
// 版本 8 的四段：每段 12 个 uint32 平铺（48 个字段、192 字节，1048～1236），段 n 从 RKGPU_VIDEO_STATE_SIZE_V7 +
//   48u × n 起；偏移与参考脚本 vjk_ref.py 第 10 节的输出相同，已有字段的偏移不变
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Submit) == RKGPU_VIDEO_STATE_SIZE_V7 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Last) == 1084u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0Node) == 1088u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe0InflightMax) == 1092u,
                      "VEPU121 core 0 segment: Jpe0Submit 1048, Jpe0Node 1088, Jpe0InflightMax 1092");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1Submit) == 1096u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1Last) == 1132u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1Node) == 1136u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe1InflightMax) == 1140u,
                      "VEPU121 core 1 segment: Jpe1Submit 1096, Jpe1Node 1136, Jpe1InflightMax 1140");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2Submit) == 1144u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2Last) == 1180u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2Node) == 1184u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe2InflightMax) == 1188u,
                      "VEPU121 core 2 segment: Jpe2Submit 1144, Jpe2Node 1184, Jpe2InflightMax 1188");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3Submit) == 1192u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3Last) == 1228u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3Node) == 1232u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3InflightMax) == 1236u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Jpe3InflightMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V8,
                      "VEPU121 core 3 segment: Jpe3Submit 1192, Jpe3Node 1232, Jpe3InflightMax 1236 ends "
                      "the version 8 prefix at 1240");
// 版本 9 的三段：Rg0、Rg1 两段与 Jpe 段同一口径，每段 12 个 uint32 平铺（24 个字段、96 字节，1240～1335），段 n 从
//   RKGPU_VIDEO_STATE_SIZE_V8 + 48u × n 起；RgMc 段 4 个字段（16 字节，1336～1351）；偏移与参考脚本 vpk_ref.py
//   第 4 节的输出相同，已有字段的偏移不变
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Submit) == RKGPU_VIDEO_STATE_SIZE_V8 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Last) == 1276u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0Node) == 1280u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Rg0InflightMax) == 1284u,
                      "RGA3 core 0 segment: Rg0Submit 1240, Rg0Node 1280, Rg0InflightMax 1284");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Submit) == 1288u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Last) == 1324u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1Node) == 1328u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, Rg1InflightMax) == 1332u,
                      "RGA3 core 1 segment: Rg1Submit 1288, Rg1Node 1328, Rg1InflightMax 1332");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcNodeInflightMax) == 1336u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcPairStart) == 1340u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcOrderHeld) == 1344u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcOrderHeldMax) == 1348u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, RgMcOrderHeldMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V9,
                      "RGA3 node segment: RgMcNodeInflightMax 1336, RgMcPairStart 1340, RgMcOrderHeld 1344, "
                      "RgMcOrderHeldMax 1348 ends the version 9 prefix at 1352");
// 版本 10 的一段：Iep 段与 VDPU121 段同一口径，12 个 uint32 平铺（1352～1399）；偏移与参考脚本 vpk_ref.py
//   第 4 节的输出相同，已有字段的偏移不变
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, IepSubmit) == RKGPU_VIDEO_STATE_SIZE_V9 &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepLast) == 1388u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepNode) == 1392u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepInflightMax) == 1396u &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepInflightMax) + 4u == RKGPU_VIDEO_STATE_SIZE_V10,
                      "IEP2 segment (version 10): IepSubmit 1352, IepNode 1392, IepInflightMax 1396 ends the "
                      "struct at 1400");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, VdecNode) == 144, "video_state.VdecNode at 144");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Node) == 152, "video_state.Av1Node at 152");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncInflightMax) == 164, "video_state.EncInflightMax at 164");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Nodes) == 8, "video_state.Nodes at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, VideoEnable) == 12, "video_state.VideoEnable at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Running) == 16, "video_state.Running at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Submit) == 20, "video_state.Submit at 20");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Last) == 60, "video_state.Last at 60");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Submit) == 64, "video_state.Av1Submit at 64");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, Av1Last) == 100, "video_state.Av1Last at 100");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncSubmit) == 104, "video_state.EncSubmit at 104");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncOk) == 108, "video_state.EncOk at 108");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncStart) == 112, "video_state.EncStart at 112");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncDone) == 116, "video_state.EncDone at 116");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncFail) == 120, "video_state.EncFail at 120");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncTimeout) == 124, "video_state.EncTimeout at 124");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncReset) == 128, "video_state.EncReset at 128");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncReject) == 132, "video_state.EncReject at 132");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncFault) == 136, "video_state.EncFault at 136");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, EncLast) == 140, "video_state.EncLast at 140");

// =====================================================================================================================
// 16e.1 编码段的换算（版本 3 追加）：把驱动内部的计数换算出参的十个字段。函数放在本头，驱动（escape.c 的
//      RkgEscVideoState）与主机单测走同一份实现（与信封 ABI 受理、编码结果段的做法相同）。
//      · "编码没有运行过"的判据是编码单元的 UpCount 为 0：本次加载期间编码上电链一次也没有完成。这时整段
//        写 0（见 §16e 的编码段注释）。上电链完成过、此后已下电时照实给累计计数与最后一次读数。
//      · 单值计数在驱动里是 32 位（volatile LONG，Interlocked 累加），原样搬进同宽度的出参字段。
//      · 按原因计的合计（拒绝）在驱动里按 64 位求和，再饱和到 32 位：原因多、累计可能超过 32 位，回绕成一个小
//        数字会让人以为没有拒绝过。
// =====================================================================================================================

#pragma pack(push, 8)
// 编码段的来源：十个字段一一对应，Seen 是上面那个"运行过"的判据。
typedef struct _RKG_VID_STATE_ENC_CNT {
  uint32_t Seen;      // 1 = 编码上电链在本次加载期间完成过（照来源填）；0 = 整段写 0
  uint32_t Submit;    // VidSubmit
  uint32_t Ok;        // VidSubmitOk
  uint32_t Start;     // VidJobStart
  uint32_t Done;      // VidJobDone
  uint32_t Fail;      // VidJobFail
  uint32_t Timeout;   // VidTimeout
  uint32_t Reset;     // VidRecover
  uint64_t Reject;    // VidReject[] 的合计（64 位：写入出参时饱和到 32 位）
  uint64_t Fault;     // VidPfReported（同上）
  uint32_t Last;      // VidLastStatus（最近一次判过的 0x02C 读数，原值）
} RKG_VID_STATE_ENC_CNT;
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_STATE_ENC_CNT) == 56, "RKG_VID_STATE_ENC_CNT is 56 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_STATE_ENC_CNT, Reject) == 32, "RKG_VID_STATE_ENC_CNT.Reject at 32");

// 64 位的合计写进 32 位的出参字段：超过 0xFFFFFFFF 时写 0xFFFFFFFF，不回绕。
static __inline uint32_t
RkgpuVidStateSat32 (uint64_t V)
{
  return (V > (uint64_t)0xFFFFFFFFu) ? (uint32_t)0xFFFFFFFFu : (uint32_t)V;
}

// 填编码段：Seen 为 0（Src 为 NULL 时按 0 处理）时十个字段全写 0；否则照来源填，两个 64 位的合计饱和。
//   Out 是 rkgpu_video_state 的指针，调用方已清过整块；本函数只写编码段的十个字段，其余段不动。
static __inline void
RkgpuVidStateEncFill (rkgpu_video_state *Out, const RKG_VID_STATE_ENC_CNT *Src)
{
  uint32_t Seen = ((Src != NULL) && (Src->Seen != 0u)) ? 1u : 0u;

  if (Seen != 0u) {
    Out->EncSubmit  = Src->Submit;
    Out->EncOk      = Src->Ok;
    Out->EncStart   = Src->Start;
    Out->EncDone    = Src->Done;
    Out->EncFail    = Src->Fail;
    Out->EncTimeout = Src->Timeout;
    Out->EncReset   = Src->Reset;
    Out->EncReject  = RkgpuVidStateSat32(Src->Reject);
    Out->EncFault   = RkgpuVidStateSat32(Src->Fault);
    Out->EncLast    = Src->Last;
  } else {
    Out->EncSubmit  = 0u;
    Out->EncOk      = 0u;
    Out->EncStart   = 0u;
    Out->EncDone    = 0u;
    Out->EncFail    = 0u;
    Out->EncTimeout = 0u;
    Out->EncReset   = 0u;
    Out->EncReject  = 0u;
    Out->EncFault   = 0u;
    Out->EncLast    = 0u;
  }
}

// =====================================================================================================================
// 16e.2 出参的版本与长度（版本 4 追加）：驱动按调用方给的出参容量回最新的、放得下的版本。码表的最小出参是版本 3
//      的长度，所以容量只够版本 3 的调用方（按旧头编的用户态）照旧收到版本 3 的 144 字节；容量只够版本 4 的调用方
//      收到版本 4 的 168 字节；容量只够版本 5 的调用方收到版本 5 的 264 字节；容量只够版本 6 的调用方收到版本 6 的
//      392 字节；容量只够版本 7 的调用方收到版本 7 的 1048 字节；容量只够版本 8 的调用方收到版本 8 的 1240 字节；
//      容量只够版本 9 的调用方收到版本 9 的 1352 字节；容量够版本 10 时返回 1400 字节。函数放在本头，驱动
//      （escape.c 的 RkgEscVideoState）与主机单测走同一份实现。
// =====================================================================================================================

// 出参容量 Cap（信封 total_size 减 32）→ 写多少字节：放得下版本 10 时回 sizeof(rkgpu_video_state)，只放得下版本 9 时
//   返回 RKGPU_VIDEO_STATE_SIZE_V9，只放得下版本 8 时返回 RKGPU_VIDEO_STATE_SIZE_V8，只放得下版本 7 时回
//   RKGPU_VIDEO_STATE_SIZE_V7，只放得下版本 6 时返回 RKGPU_VIDEO_STATE_SIZE_V6，只放得下版本 5 时回
//   RKGPU_VIDEO_STATE_SIZE_V5，只放得下版本 4 时返回 RKGPU_VIDEO_STATE_SIZE_V4，只放得下版本 3 时回
//   RKGPU_VIDEO_STATE_SIZE_V3，更小时返回 0（分发层按码表已拒绝，走不到）。*Version 写对应的版本号（返回 0 时写 0）。
static __inline uint32_t
RkgpuVidStateOutBytes (uint32_t Cap, uint32_t *Version)
{
  uint32_t Bytes = 0u;
  uint32_t Ver = 0u;

  if (Cap >= (uint32_t)sizeof(rkgpu_video_state)) {
    Bytes = (uint32_t)sizeof(rkgpu_video_state);
    Ver = RKGPU_VIDEO_STATE_VERSION;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V9) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V9;
    Ver = RKGPU_VIDEO_STATE_VERSION_9;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V8) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V8;
    Ver = RKGPU_VIDEO_STATE_VERSION_8;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V7) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V7;
    Ver = RKGPU_VIDEO_STATE_VERSION_7;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V6) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V6;
    Ver = RKGPU_VIDEO_STATE_VERSION_6;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V5) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V5;
    Ver = RKGPU_VIDEO_STATE_VERSION_5;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V4) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V4;
    Ver = RKGPU_VIDEO_STATE_VERSION_4;
  } else if (Cap >= RKGPU_VIDEO_STATE_SIZE_V3) {
    Bytes = RKGPU_VIDEO_STATE_SIZE_V3;
    Ver = RKGPU_VIDEO_STATE_VERSION_3;
  }
  if (Version != NULL) {
    *Version = Ver;
  }
  return Bytes;
}

// =====================================================================================================================
// 16e.3 虚拟机进程的调用方只收头五项（来宾分级）。宿主的作业计数对来宾是信息外泄：RkgEscVideoState 填完全部字段
//      之后按分发层写进 Req 的 CallerIsVm 调本函数，把偏移 20 起的字段（各段计数、节点序与在途最大值，含 VDPU121
//      段的 LegNode）清零，只留 Size、Version、Nodes、VideoEnable、Running 五项。来宾的能力查询只读这五项。函数放在
//      本头，驱动与主机单测走同一份实现（与 §16e.1、§16e.2 的做法相同）。
//      LegNode 必须与计数一起清 0：来宾的 kmod 按它判断有没有 VDPU121 的快照（pan_wddm_kmod_video_v121_counts_from_state
//      在 LegNode 为 0 时回 false），判据函数 LegacyV121JobJudge 对"没有快照"判通过；只清计数而留着 LegNode，来宾
//      每一帧都读到三项增量为 0、判成 LEGACY_V121_JOB_DEFERRED，补提满 LEGACY_RESET_RETRY_MAX 次之后报失败，
//      来宾的 MPEG-1/2、MPEG-4、H.263 与 VP8 解码全部失败。
//      代价：来宾里落在 VDPU121 单元复位窗口内那一帧不再补提（见 docs/virtualization/kmd-pv/escape-policy/）。
// =====================================================================================================================

// 头五项占的字节数（Size 0、Version 4、Nodes 8、VideoEnable 12、Running 16）
#define RKGPU_VIDEO_STATE_GUEST_KEEP 20u

// 把 [20, Bytes) 清零：Bytes 是本次写出的字节数（RkgpuVidStateOutBytes 的结果），因此不会写到调用方缓冲之外。
//   Bytes 不大于头五项、或 Out 为 NULL 时什么都不做。
static __inline void
RkgpuVidStateGuestScrub (rkgpu_video_state *Out, uint32_t Bytes)
{
  uint8_t *Raw = (uint8_t *)Out;
  uint32_t Off;

  if ((Out == NULL) || (Bytes <= (uint32_t)RKGPU_VIDEO_STATE_GUEST_KEEP)) {
    return;
  }
  for (Off = RKGPU_VIDEO_STATE_GUEST_KEEP; Off < Bytes; Off++) {
    Raw[Off] = 0u;
  }
}

// =====================================================================================================================
// 16j. Escape 0xE11 VIDEO_UNITS 的出参：每个视频单元的上电结论与电源状态（公开级、只读，与 0xE0E 同一套属性）。
//      视频单元按需上电：启动设备与回到 D0 时一个单元都不上电，第一个打开这个节点的视频上下文或第一笔视频作业
//      到达时才把节点带回 F0，空闲之后返回 F1。这条 Escape 回答"每个单元现在上电了没有、上电用了几毫秒、没有上电时
//      停在哪一步、原因与读数是什么"。字段全部取自驱动的记录（GPU_VIDEO 的 Ready[]），不读寄存器，因此设备在任何
//      电源状态下都可以查询。unit_count 固定 14（RKG_VID_UNIT_COUNT），下标是单元表的下标（vdec0、AV1、编码核 0、
//      vdec1、编码核 1、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核、IEP2；与 0xE07 的单元号不同），name 字段给出
//      硬件块名（"VDPU381" 一类）。
//      结论行的格式见 video_calc.h 的 RkgVidCalcUnitLine：
//        video unit <n>: ready in <ms> ms (<要点>)
//        video unit <n>: not ready: <步骤> <原因> (<读数>)
// =====================================================================================================================

#define RKGPU_VIDEO_UNITS_VERSION          1u
#define RKGPU_VIDEO_UNITS_COUNT            14u      // RKG_VID_UNIT_COUNT
#define RKGPU_VIDEO_UNITS_FLAG_HAVE        0x1u     // 有一行结论
#define RKGPU_VIDEO_UNITS_FLAG_READY       0x2u     // 这一行是就绪
#define RKGPU_VIDEO_UNITS_FLAG_POWERED     0x4u     // 单元现在上电（在运行）
#define RKGPU_VIDEO_UNITS_FLAG_SWITCH      0x8u     // 开关要求上电（Parameters\Video* 的换算结果）
#define RKGPU_VIDEO_UNITS_FLAG_BROKEN      0x10u    // 单元标为失效（上电链失败，设备重新启动之前不再上电）
#define RKGPU_VIDEO_UNITS_AGE_NONE         0xFFFFFFFFu

// 未就绪停在的步骤（与 video_calc.h 的 RKG_VID_UNIT_STEP_* 同值）
#define RKGPU_VIDEO_UNIT_STEP_NONE         0u
#define RKGPU_VIDEO_UNIT_STEP_SWITCH       1u
#define RKGPU_VIDEO_UNIT_STEP_HWSCH        2u
#define RKGPU_VIDEO_UNIT_STEP_PREREQ       3u
#define RKGPU_VIDEO_UNIT_STEP_CHAIN        4u
#define RKGPU_VIDEO_UNIT_STEP_STATE        5u

#pragma pack(push, 8)
typedef struct rkgpu_video_units_unit {
  uint32_t          flags;             //  0 RKGPU_VIDEO_UNITS_FLAG_*
  uint32_t          step;              //  4 未就绪停在的步骤（RKGPU_VIDEO_UNIT_STEP_*）
  uint32_t          chain_step;        //  8 上电链停在第几步（0 = 不在链里）
  uint32_t          elapsed_ms;        // 12 最近一次上电的用时（毫秒）
  uint32_t          age_ms;            // 16 有结论时为 0，没有结论时为 RKGPU_VIDEO_UNITS_AGE_NONE（记录里没有时刻
                                       //    字段，保留给以后加）
  uint32_t          state;             // 20 单元状态（RKG_VID_ST_*：0 = 正常，1 = 失效）
  uint32_t          up_count;          // 24 上电链完成的次数
  uint32_t          down_count;        // 28 下电链完成的次数
  uint32_t          last_value;        // 32 上电链失败那一笔的期望值
  uint32_t          last_read;         // 36 上电链失败那一笔的读数
  uint32_t          hwid;              // 40 最近一次上电读到的产品号（0 = 没有读到）
  uint32_t          reserved;          // 44 0
  char              name[24];          // 48 单元名（ASCII，NUL 结尾；"VDPU381" 一类）
  char              line[192];         // 72 结论行（ASCII，NUL 结尾）
} rkgpu_video_units_unit;              // 264

typedef struct rkgpu_video_units_out {
  uint32_t                size;        //  0 sizeof(rkgpu_video_units_out)
  uint32_t                version;     //  4 1
  uint32_t                query_ms;    //  8 查询时刻（本次开机的毫秒数）
  uint32_t                unit_count;  // 12 后面跟几个单元（固定 14）
  uint32_t                nodes;       // 16 报给系统的节点数（含节点 0）
  uint32_t                components;  // 20 视频组件数（含组件 0）
  uint32_t                reported;    // 24 报给系统的组件数（VideoRtpm 为 1 时等于 components）
  uint32_t                rtpm_mode;   // 28 Parameters\VideoRtpm 的开关取值
  uint32_t                powered;     // 32 现在上电的单元数
  uint32_t                ready;       // 36 最近一次结论为就绪的单元数
  uint32_t                switching;   // 40 1 = 一次节点的上电或下电正在进行
  uint32_t                reserved;    // 44 0
  rkgpu_video_units_unit  Unit[RKGPU_VIDEO_UNITS_COUNT];   // 48 每个单元一份（每份 264 字节）
} rkgpu_video_units_out;               // 3744
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_units_unit) == 264, "rkgpu_video_units_unit is 264 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_units_out) == 3744, "rkgpu_video_units_out is 3744 bytes");

// =====================================================================================================================
// 21. 视频上下文私有数据与视频提交私有数据（只追加，不改任何现有值，ABI 版本不变）。
//     视频单元没有命令处理器：一次作业就是一张寄存器写表。用户态驱动（mesa 的 src/rockchip/vcodec/）把 DXVA 结构换算成
//     寄存器号与值的列表，内核按 docs/video/engine/validation 的白名单核对后逐条写进单元，再写启动位。因此本节的表放在
//     私有数据里，不放在 DMA 缓冲里：单元不读命令流，DMA 缓冲的内容被忽略（DmaBufferSize 填下限只是满足系统要求）。
//     · 建上下文：DXGKARG_CREATECONTEXT.pPrivateDriverData = RKG_VID_CTX_PRIV（16 B）。只用来区分"这个上下文是视频
//       上下文"与四项受理条件（magic、版本、单元号、标志）；受理规则见 docs/video/engine/nodes/reference.md。
//     · 每次提交：DXGKARG_SUBMITCOMMANDVIRTUAL.pPrivateDriverData = RKG_VID_SUB_PRIV（解码，3088 B）或
//       RKG_VID_SUB_ENC_PRIV（编码，16408 B）；条目数组接在 16 字节的固定头之后，见下方 Layout 注释。报哪一份由建上下文
//       时报告的 DmaBufferPrivateDataSize 决定：解码节点报 3088，编码节点报 16408。
//     · 头的 16 字节顺序固定：magic 4 + 版本 2 + 单元 2 + 格式 2 + 条目数 2 + 标志 4；条目从偏移 16 起，每条 8 字节。
//       解码的写表与编码的写表（RKG_VID_SUB_PRIV_VEPU580，16400 B）头逐字段相同，只有条目数组的长度不同。
//     · 编码的提交在写表之后再接 8 字节的用户序号（RKG_VID_SUB_ENC_PRIV.UserSeq）：内核把它原样写进这个作业在结果环
//       里的那一项，用户态按它用 0xE0A 取结果（§21.1）。序号由用户态给，因为系统给的提交栅栏号用户态无法取得；一次可以
//       有多帧在途，每帧按自己的序号取。序号放在写表之后而不放进头：头与写表的布局是写表库的产物，解码与编码共用。
//     · 条目数上限按单元取：单元 1、2、4、5、7、8 是 RKG_VID_SUB_MAX_ENTRIES = 384，单元 3 是
//       RKG_VID_SUB_MAX_ENTRIES_VEPU580 = 2048，单元 6 是 RKG_VID_SUB_MAX_ENTRIES_VEPU121 = 384。超上限时校验把
//       整条提交拒掉（原因码 COUNT），不截断：截断会启动一个缺寄存器的作业，结果不可预测。
//       VEPU580 编码核每帧写七段约 1,400 个寄存器，因此它的上限比解码的大；VEPU121 每帧写 184 个寄存器；
//       RGA3 每作业写满命令段的 48 个寄存器；IEP2 每作业写满 60 个配置寄存器。
//     · 内核自管的寄存器（产品号 0x000、启动 0x028、软复位 0x02C、中断 0x380、工作计数 0x41C、性能选择 0x424～0x430，
//       以及 0x458 以上的清 cache 与总线调优）不因为出现在写表里就被受理：哪些偏移允许用户态写归作业校验，本节的格式
//       只负责把偏移与值传下来，见 docs/video/engine/validation/reference.md 第 1 节。
//     · 各单元号与各自收的格式号（作业校验按它核对头里的格式号）：
//       单元 1（VDPU381）收 0（HEVC）、1（H.264）、2（VP9）；
//       单元 2（VDPU981）只收 17（AV1）；
//       单元 3（VEPU580）收 0x100（H.264 编码）与 0x101（HEVC 编码）；
//       单元 4（VDPU121）收 0x201（MPEG-4）、0x202（H.263）、0x205（MPEG-2）、0x206（MPEG-1）、0x20A（VP8）；
//       单元 5（rkjpegd）只收 0x300（JPEG）；
//       单元 6（VEPU121）只收 0x402（JPEG 编码）。编码节点的私有数据是 RKG_VID_SUB_ENC_PRIV（16408 字节，
//       与单元 3 相同），条目上限 384。
//       单元 7（RGA3）只收 0x500，提交私有数据与单元 1 相同（RKG_VID_SUB_PRIV，3088 字节），条目上限 384；
//       写表只含命令段 0x100～0x1BC 的 48 个寄存器，系统段 0x000～0x04C 与 +0xF00 的 IOMMU 由内核管，用户态写不到。
//       单元 8（IEP2）只收 0x600，提交私有数据是 RKG_VID_SUB_ENC_PRIV（16408 字节，与单元 3、6 相同：写表之后接
//       8 字节的用户序号，检测结果按序号取回），条目上限 384；写表含 60 个配置寄存器（0x004～0x17C），
//       0x000 帧启动、0x008 工作模式、0x010 门控、0x020～0x02C 中断四个寄存器、0x050～0x05C 超时与调试计数与
//       +0x800 的 IOMMU 由内核管，用户态写不到。
//       单元 4、5 的视频上下文由各自的节点受理；节点没有报出时，建上下文按"节点的单元不符"拒绝。以后加单元号与
//       格式号都在同一张表里追加，条目编码不变。
//     · 节点名的显示串（RKG_VID_NODE_NAME_STR_*）：内核在节点元数据的 FriendlyName 里报它，用户态驱动按它找节点，
//       两边用同一份串。
//     布局、magic 的分配、版本的演进与理由见 docs/video/engine/submit-format/{README,design,reference}.md。
// =====================================================================================================================

#define RKG_VID_CTX_PRIV_MAGIC       'VKGR'         // = 0x564B4752（§9 'XKGR'、§10 'SKGR'、§18 'HKGR' 的同族写法）
#define RKG_VID_CTX_PRIV_VERSION     1u
#define RKG_VID_CTX_PRIV_SIZE        16u            // 受理的最小长度；长于它时只用前 16 字节
#define RKG_VID_CTX_FLAGS_NONE       0u             // 本批位未定义；非 0 时接受并写一行 D 级日志，不拒绝

#define RKG_VID_SUB_PRIV_MAGIC       'WKGR'         // = 0x574B4752
#define RKG_VID_SUB_PRIV_VERSION     1u
#define RKG_VID_SUB_HDR_SIZE         16u            // magic 4 + 版本 2 + 单元 2 + 格式 2 + 条目数 2 + 标志 4
#define RKG_VID_SUB_MAX_ENTRIES      384u           // 单元 1、2 的条目数组上限；超过时整条提交被拒，不截断
#define RKG_VID_SUB_PRIV_SIZE        3088u          // = 16 + 384 × 8，384 条写表的长度（RGA3 与旧解码调用方的提交长度）
#define RKG_VID_SUB_DEC_PRIV_SIZE    3096u          // = 3088 + 8（用户序号），解码节点的 DmaBufferPrivateDataSize 填该值
#define RKG_VID_SUB_UNIT_VDPU381     1u             // 单元号：VDPU381（节点 1 的 vdec0）
#define RKG_VID_SUB_UNIT_VDPU981     2u             // 单元号：VDPU981（节点 2 的 AV1 解码器）
#define RKG_VID_SUB_UNIT_VEPU580     3u             // 单元号：VEPU580（编码核 0；节点序由节点表给）
#define RKG_VID_SUB_FMT_HEVC         0u             // 格式号：HEVC（与 VDPU381 reg009 的 dec_mode、厂商内核的 RKVDEC_FMT_H265D 同号）
#define RKG_VID_SUB_FMT_H264         1u             // 格式号：H.264
#define RKG_VID_SUB_FMT_VP9          2u             // 格式号：VP9（与 VDPU381 reg009 的 dec_mode、厂商内核的 RKVDEC_FMT_VP9D 同号）
#define RKG_VID_SUB_FMT_AV1          17u            // 格式号：AV1（与 VDPU981 swreg3 的 dec_mode 同号）；单元 2 只收它
// 编码的格式号与解码的不重叠：0x100 加编码标准号（0x100 = H.264，第二段的 0x101 = HEVC）。为什么不用 0、1、2：这两个
//   数字在单元 1 里已经各指一种解码格式，靠单元号区分时同一张写表会随节点序改变含义
#define RKG_VID_SUB_FMT_H264E        0x100u         // 格式号：H.264 编码；单元 3 收它与 0x101
#define RKG_VID_SUB_FMT_H265E        0x101u         // 格式号：HEVC 编码；单元 3 收它与 0x100

// VDPU121 与 rkjpegd 的单元号与格式号。VDPU121 的格式号取 0x200 | dec_mode：低 4 位等于寄存器 53（0x0D4）[3:0] 的
//   dec_mode，作业校验据此核对写表里 0x0D4 的值与头里的格式号一致；不直接用 dec_mode 1、2，因为它们与单元 1 的 H.264、
//   VP9 同号。0x2xx 整段给 VDPU121，0x3xx 给 rkjpegd，与编码的 0x1xx 同一族写法
#define RKG_VID_SUB_UNIT_VDPU121     4u             // 单元号：VDPU121（MPEG-1/2、MPEG-4、H.263、VP8 解码）
#define RKG_VID_SUB_UNIT_RKJPEGD     5u             // 单元号：rkjpegd（JPEG 解码）
#define RKG_VID_SUB_FMT_MPEG4        0x201u         // 格式号：MPEG-4 Part 2（dec_mode 1）；单元 4
#define RKG_VID_SUB_FMT_H263         0x202u         // 格式号：H.263（dec_mode 2）；单元 4
#define RKG_VID_SUB_FMT_MPEG2        0x205u         // 格式号：MPEG-2（dec_mode 5）；单元 4
#define RKG_VID_SUB_FMT_MPEG1        0x206u         // 格式号：MPEG-1（dec_mode 6）；单元 4
#define RKG_VID_SUB_FMT_VP8          0x20Au         // 格式号：VP8（dec_mode 10）；单元 4
#define RKG_VID_SUB_FMT_JPEG         0x300u         // 格式号：JPEG；单元 5 只收它
#define RKG_VID_SUB_UNIT_VEPU121     6u             // 单元号：VEPU121（四核 JPEG 编码）
#define RKG_VID_SUB_FMT_JPEGE        0x402u         // 格式号：JPEG 编码；低 4 位等于 0x19C[5:4] 的格式码 2
#define RKG_VID_SUB_MAX_ENTRIES_VEPU121 384u        // 单元 6 的条目上限；提交私有数据仍用 RKG_VID_SUB_ENC_PRIV

// RGA3（两核二维加速）的单元号与格式号。写表只含命令段 0x100～0x1BC 的 48 个寄存器：系统段 0x000～0x04C（含
//   SYS_CTRL 的模式与启动位、VERSION_NUM、中断四个寄存器）与 +0xF00 的 IOMMU 由内核管，用户态写不到。
//   两核能力相同、共用一份写表，报同一个节点，因此只有一个单元号与一个格式号；私有数据与条目上限同单元 1
#define RKG_VID_SUB_UNIT_RGA3        7u             // 单元号：RGA3（两核二维加速）
#define RKG_VID_SUB_FMT_RGA3         0x500u         // 格式号：RGA3 的二维命令写表；0x5xx 段给 RGA3

// IEP2（去隔行）的单元号与格式号。提交私有数据同单元 3、6 的 RKG_VID_SUB_ENC_PRIV：写表之后接 8 字节的用户序号，
//   每作业的检测结果按序号取回。写表含 60 个配置寄存器（0x004～0x17C，按手册的配置寄存器的全集）；0x000 帧启动、
//   0x008 工作模式、0x010 门控、0x020～0x02C 中断四个寄存器、0x050～0x05C 超时与调试计数、+0x800 的 IOMMU 由内核管，
//   用户态写不到。0x004 的 bit19～22 是复位与保护位，作业校验要求用户值为 0
#define RKG_VID_SUB_UNIT_IEP2        8u             // 单元号：IEP2（去隔行）
#define RKG_VID_SUB_FMT_IEP2         0x600u         // 格式号：IEP2 的配置写表；0x6xx 段给 IEP2

// 视频节点的显示名：节点元数据的 FriendlyName 填宽字符的一份（名字加 _W），用户态驱动按窄字符的一份比较。两份逐字
//   相同；VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD 是 7 个字符，VEPU121-0～3 是 9 个字符，RGA3、IEP2 是 4 个字符
#define RKG_VID_NODE_NAME_STR_VDPU381   "VDPU381"
#define RKG_VID_NODE_NAME_STR_VDPU981   "VDPU981"
#define RKG_VID_NODE_NAME_STR_VEPU580   "VEPU580"
#define RKG_VID_NODE_NAME_STR_VDPU121   "VDPU121"
#define RKG_VID_NODE_NAME_STR_RKJPEGD   "RKJPEGD"
#define RKG_VID_NODE_NAME_STR_RGA3      "RGA3"
#define RKG_VID_NODE_NAME_STR_IEP2      "IEP2"
#define RKG_VID_NODE_NAME_STR_VEPU121_0 "VEPU121-0"
#define RKG_VID_NODE_NAME_STR_VEPU121_1 "VEPU121-1"
#define RKG_VID_NODE_NAME_STR_VEPU121_2 "VEPU121-2"
#define RKG_VID_NODE_NAME_STR_VEPU121_3 "VEPU121-3"
#define RKG_VID_NODE_NAME_STR_VDPU381_W L"VDPU381"
#define RKG_VID_NODE_NAME_STR_VDPU981_W L"VDPU981"
#define RKG_VID_NODE_NAME_STR_VEPU580_W L"VEPU580"
#define RKG_VID_NODE_NAME_STR_VDPU121_W L"VDPU121"
#define RKG_VID_NODE_NAME_STR_RKJPEGD_W L"RKJPEGD"
#define RKG_VID_NODE_NAME_STR_RGA3_W    L"RGA3"
#define RKG_VID_NODE_NAME_STR_IEP2_W    L"IEP2"
#define RKG_VID_NODE_NAME_STR_VEPU121_0_W L"VEPU121-0"
#define RKG_VID_NODE_NAME_STR_VEPU121_1_W L"VEPU121-1"
#define RKG_VID_NODE_NAME_STR_VEPU121_2_W L"VEPU121-2"
#define RKG_VID_NODE_NAME_STR_VEPU121_3_W L"VEPU121-3"

// 编码核的条目数组上限与提交私有数据的长度：编码核每帧整套写七段寄存器（约 1,400 个），解码的 384 条不够
#define RKG_VID_SUB_MAX_ENTRIES_VEPU580 2048u       // 单元 3 的条目数组上限；超过时整条提交被拒，不截断
#define RKG_VID_SUB_PRIV_SIZE_VEPU580 16400u        // = 16 + 2048 × 8，编码写表的长度
#define RKG_VID_SUB_ENC_PRIV_SIZE    16408u         // = 16400 + 8（用户序号），编码节点的 DmaBufferPrivateDataSize 填这个值

// 编码核 0 的 core 时钟（kHz）：594 MHz 是上电时分频的目标值（GPLL ÷2），由库的写表计算使用——看门狗 0x038 的时限按
//   一帧的像素数分 50、100、200、400 毫秒四档，每毫秒的计数是 core 时钟除以 256（594 MHz 时为 2320）。内核写这一笔
//   之前不查它：用户态与内核各自算，取值由本常量统一
#define RKG_VID_VENC_CORE_CLK_KHZ    594000u

#define RKG_VID_REG_F_IOVA           0x0001u        // 条目标志 bit0：Value 是 GPU 虚拟地址（写表里只放地址，数据另传）
#define RKG_VID_REG_F_RSVD           0xFFFEu        // bit1～bit15 保留；置了非 0 时整条提交失败，不静默忽略
#define RKG_VID_REG_BASE             0x000u         // 单元 1 可写偏移的下界（保守取 0：产品号 0x000 由校验拒绝）
#define RKG_VID_REG_LIMIT            0x458u         // 单元 1 可写偏移的上界（厂商作业寄存器表 279 个 × 4 − 4）；单元 2 见作业校验

#pragma pack(push, 8)
typedef struct _RKG_VID_CTX_PRIV {
  uint32_t          Magic;             //  0 RKG_VID_CTX_PRIV_MAGIC
  uint16_t          Version;           //  4 RKG_VID_CTX_PRIV_VERSION
  uint16_t          Unit;              //  6 1 = VDPU381（节点 1），2 = VDPU981（节点 2），3 = VEPU580（节点 1、2 或 3）；
                                       //    与节点表给该节点序的单元号一致
  uint32_t          Flags;             //  8 RKG_VID_CTX_FLAGS_NONE；非 0 时接受并写日志
  uint32_t          Reserved;          // 12 0
} RKG_VID_CTX_PRIV;                     // 16 B

typedef struct _RKG_VID_REG_ENTRY {
  uint16_t          Reg;               //  0 单元内寄存器的字节偏移（4 的倍数；单元 1 为 RKG_VID_REG_BASE～RKG_VID_REG_LIMIT，
                                       //    单元 2 为 0x008～0x628）。不是寄存器序号：厂商寄存器宏与设备树都按字节偏移写
  uint16_t          Flags;             //  2 RKG_VID_REG_F_*（bit0 = 值是 IOVA；其余位保留）
  uint32_t          Value;             //  4 写进寄存器的值（单元的所有寄存器都是 32 位）
} RKG_VID_REG_ENTRY;                    // 8 B

typedef struct _RKG_VID_SUB_PRIV {
  uint32_t          Magic;             //  0 'WKGR'
  uint16_t          Version;           //  4 1
  uint16_t          Unit;              //  6 1 = VDPU381
  uint16_t          Format;            //  8 0 = HEVC，1 = H.264，2 = VP9
  uint16_t          Count;             // 10 条目数 0～RKG_VID_SUB_MAX_ENTRIES；0 是合法提交（只写内核自管的寄存器）
  uint32_t          Flags;             // 12 位未定义，置 0；保留位非 0 时整条提交失败
  RKG_VID_REG_ENTRY Entry[RKG_VID_SUB_MAX_ENTRIES];   // 16 起，每条 8 B
} RKG_VID_SUB_PRIV;                     // 16 + 384 × 8 = 3088 B

// 编码节点（单元 3）的提交私有数据：头与 RKG_VID_SUB_PRIV 逐字段相同（用户态按同一份代码填头，只有条目数组放得下
//   更多条），长度 16400 B。两份分开声明而不是声明一个"头 + 变长数组"：系统按建上下文时报告的 DmaBufferPrivateDataSize
//   切分每次提交，两份的长度都是编译期常量，用户态与内核各取各的那一份。
typedef struct _RKG_VID_SUB_PRIV_VEPU580 {
  uint32_t          Magic;             //  0 'WKGR'（与解码的同一个 magic）
  uint16_t          Version;           //  4 1
  uint16_t          Unit;              //  6 3 = VEPU580
  uint16_t          Format;            //  8 0x100 = H.264 编码，0x101 = HEVC 编码
  uint16_t          Count;             // 10 条目数 0～RKG_VID_SUB_MAX_ENTRIES_VEPU580
  uint32_t          Flags;             // 12 位未定义，置 0；保留位非 0 时整条提交失败
  RKG_VID_REG_ENTRY Entry[RKG_VID_SUB_MAX_ENTRIES_VEPU580];   // 16 起，每条 8 B
} RKG_VID_SUB_PRIV_VEPU580;             // 16 + 2048 × 8 = 16400 B

// 编码节点每次提交的私有数据：写表之后接用户序号。UserSeq 由用户态逐帧给（0 表示不取结果：结果环按原样写，但 0xE0A 不受理
//   序号 0），内核不核它的取值，只原样写进结果环的那一项；同一个序号用了两次时 0xE0A 给最近完成的那一项。
typedef struct _RKG_VID_SUB_ENC_PRIV {
  RKG_VID_SUB_PRIV_VEPU580 Table;      //     0 写表（头与条目，按写表库的布局）
  uint64_t          UserSeq;           // 16400 用户序号
} RKG_VID_SUB_ENC_PRIV;                 // 16408 B

// 解码节点包含用户序号的提交私有数据：3088 字节写表之后紧接 8 字节用户序号，布局写法与编码节点的 RKG_VID_SUB_ENC_PRIV 相同。
//   解码节点同时受理 3088 字节（不包含 UserSeq，不写入结果环）与 3096 字节（包含非 0 UserSeq 时写入结果环，经 0xE0B 取回）。
typedef struct _RKG_VID_SUB_DEC_PRIV {
  RKG_VID_SUB_PRIV  Table;             //    0 写表（头与 384 条条目，与旧调用方的 RKG_VID_SUB_PRIV 同布局）
  uint64_t          UserSeq;           // 3088 用户序号
} RKG_VID_SUB_DEC_PRIV;                 // 3096 B
#pragma pack(pop)

// 四个长度与每个字段的偏移：任一不成立时本头无法编译（内核与用户态驱动同时编译不过）。
// 长度相同的两个字段对调（例如 SUB 的 Unit 与 Format）时长度断言仍成立，由下面逐字段的偏移挡住。
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_CTX_PRIV) == RKG_VID_CTX_PRIV_SIZE, "RKG_VID_CTX_PRIV must be 16 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_REG_ENTRY) == 8, "RKG_VID_REG_ENTRY must be 8 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_SUB_PRIV) == RKG_VID_SUB_PRIV_SIZE, "RKG_VID_SUB_PRIV is 16 + 384*8 = 3088 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Magic) == 0, "vid_ctx.Magic at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Version) == 4, "vid_ctx.Version at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Unit) == 6, "vid_ctx.Unit at 6");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Flags) == 8, "vid_ctx.Flags at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Reserved) == 12, "vid_ctx.Reserved at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_REG_ENTRY, Reg) == 0, "vid_reg.Reg at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_REG_ENTRY, Flags) == 2, "vid_reg.Flags at 2");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_REG_ENTRY, Value) == 4, "vid_reg.Value at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Magic) == 0, "vid_sub.Magic at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Version) == 4, "vid_sub.Version at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Unit) == 6, "vid_sub.Unit at 6");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Format) == 8, "vid_sub.Format at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Count) == 10, "vid_sub.Count at 10");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Flags) == 12, "vid_sub.Flags at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Entry) == RKG_VID_SUB_HDR_SIZE, "vid_sub.Entry at 16");
// 条目数组按上限声明：SizeOf == 上限 × 条目大小，两条一起锁死"16 + 3072"。
RKGPU_W_STATIC_ASSERT(sizeof(((RKG_VID_SUB_PRIV *)0)->Entry) == RKG_VID_SUB_MAX_ENTRIES * sizeof(RKG_VID_REG_ENTRY),
                      "vid_sub.Entry[384] is 3072 bytes");
RKGPU_W_STATIC_ASSERT((RKG_VID_SUB_HDR_SIZE + RKG_VID_SUB_MAX_ENTRIES * 8) == RKG_VID_SUB_PRIV_SIZE,
                      "vid_sub size = hdr 16 + 384*8");

// 编码节点的那一份：长度、每个字段的偏移、条目数组的长度，以及与解码那一份"头逐字段相同"。最后一条是两份结构唯一的
//   约定：用户态按同一个头的写法填，内核按同一个头的读法判，只有条目数组的长度不同。
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_SUB_PRIV_VEPU580) == RKG_VID_SUB_PRIV_SIZE_VEPU580,
                      "RKG_VID_SUB_PRIV_VEPU580 is 16 + 2048*8 = 16400 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Magic) == 0, "vid_sub_enc.Magic at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Version) == 4, "vid_sub_enc.Version at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Unit) == 6, "vid_sub_enc.Unit at 6");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Format) == 8, "vid_sub_enc.Format at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Count) == 10, "vid_sub_enc.Count at 10");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Flags) == 12, "vid_sub_enc.Flags at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Entry) == RKG_VID_SUB_HDR_SIZE, "vid_sub_enc.Entry at 16");
RKGPU_W_STATIC_ASSERT(sizeof(((RKG_VID_SUB_PRIV_VEPU580 *)0)->Entry) ==
                      RKG_VID_SUB_MAX_ENTRIES_VEPU580 * sizeof(RKG_VID_REG_ENTRY), "vid_sub_enc.Entry[2048] is 16384 bytes");
RKGPU_W_STATIC_ASSERT((RKG_VID_SUB_HDR_SIZE + RKG_VID_SUB_MAX_ENTRIES_VEPU580 * 8) == RKG_VID_SUB_PRIV_SIZE_VEPU580,
                      "vid_sub_enc size = hdr 16 + 2048*8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Magic) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Magic) &&
                      RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Version) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Version) &&
                      RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Unit) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Unit) &&
                      RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Format) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Format) &&
                      RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Count) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Count) &&
                      RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Flags) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Flags) &&
                      RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Entry) == RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, Entry),
                      "the encoder write table has the same 16-byte header layout as the decoder one");
// 编码的提交：写表在偏移 0（与解码一样，私有数据开头就是写表的头），用户序号紧跟在写表之后
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_SUB_ENC_PRIV) == RKG_VID_SUB_ENC_PRIV_SIZE, "RKG_VID_SUB_ENC_PRIV is 16400 + 8 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_ENC_PRIV, Table) == 0, "vid_sub_enc_priv.Table at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_ENC_PRIV, UserSeq) == RKG_VID_SUB_PRIV_SIZE_VEPU580,
                      "vid_sub_enc_priv.UserSeq right after the 16400-byte write table");
// 解码的提交（包含用户序号的一份）：3088 字节写表在偏移 0，8 字节用户序号紧跟在偏移 3088
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_SUB_DEC_PRIV) == RKG_VID_SUB_DEC_PRIV_SIZE, "RKG_VID_SUB_DEC_PRIV is 3088 + 8 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_DEC_PRIV, Table) == 0, "vid_sub_dec_priv.Table at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_VID_SUB_DEC_PRIV, UserSeq) == RKG_VID_SUB_PRIV_SIZE,
                      "vid_sub_dec_priv.UserSeq right after the 3088-byte write table");

// 判定单元号是否属于编码单元（单元 3 VEPU580、单元 6 VEPU121）；任意 IRQL 无锁纯函数；返回 1 表示是编码单元，0 表示否。
static __inline uint32_t
RkgpuVidIsEncUnit (uint32_t Unit)
{
  return ((Unit == (uint32_t)RKG_VID_SUB_UNIT_VEPU580) ||
          (Unit == (uint32_t)RKG_VID_SUB_UNIT_VEPU121)) ? 1u : 0u;
}

// 判定单元号是否属于解码单元（单元 1 VDPU381、单元 2 VDPU981、单元 4 VDPU121、单元 5 rkjpegd）；任意 IRQL 无锁纯函数；
//   返回 1 表示是解码单元，0 表示否（单元 7 RGA3 与单元 8 IEP2 不属于解码单元）。
static __inline uint32_t
RkgpuVidIsDecUnit (uint32_t Unit)
{
  return ((Unit == (uint32_t)RKG_VID_SUB_UNIT_VDPU381) ||
          (Unit == (uint32_t)RKG_VID_SUB_UNIT_VDPU981) ||
          (Unit == (uint32_t)RKG_VID_SUB_UNIT_VDPU121) ||
          (Unit == (uint32_t)RKG_VID_SUB_UNIT_RKJPEGD)) ? 1u : 0u;
}
// 单元号与格式号：三个单元号互不相同；编码的格式号大于所有解码的格式号（0、1、2、17），同一张写表不会随单元改变含义
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_UNIT_VEPU580 != RKG_VID_SUB_UNIT_VDPU381 &&
                      RKG_VID_SUB_UNIT_VEPU580 != RKG_VID_SUB_UNIT_VDPU981, "unit 3 differs from units 1 and 2");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_FMT_H264E > RKG_VID_SUB_FMT_AV1 && RKG_VID_SUB_FMT_H264E >= 0x100u,
                      "encoder formats start at 0x100, above the decoder ones");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_FMT_H265E == 0x101u && RKG_VID_SUB_FMT_H265E == RKG_VID_SUB_FMT_H264E + 1u,
                      "HEVC encoder format is 0x101, right above the H.264 one");
RKGPU_W_STATIC_ASSERT(RKG_VID_VENC_CORE_CLK_KHZ == 594000u, "the encoder core clock is 594 MHz");
// 单元 4、5 与前三个单元号互不相同；VDPU121 的格式号低 4 位等于 dec_mode（作业校验按它核对 0x0D4），JPEG 在 0x3xx 段。
//   六个新格式号都大于编码的 0x101，不与前面任何一个格式号重叠
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_UNIT_VDPU121 == 4u && RKG_VID_SUB_UNIT_RKJPEGD == 5u &&
                      RKG_VID_SUB_UNIT_VDPU121 == RKG_VID_SUB_UNIT_VEPU580 + 1u, "units 4 and 5 follow unit 3");
RKGPU_W_STATIC_ASSERT((RKG_VID_SUB_FMT_MPEG4 & 0xFu) == 1u && (RKG_VID_SUB_FMT_H263 & 0xFu) == 2u &&
                      (RKG_VID_SUB_FMT_MPEG2 & 0xFu) == 5u && (RKG_VID_SUB_FMT_MPEG1 & 0xFu) == 6u &&
                      (RKG_VID_SUB_FMT_VP8 & 0xFu) == 10u, "VDPU121 format low nibble = dec_mode of reg 53");
RKGPU_W_STATIC_ASSERT((RKG_VID_SUB_FMT_MPEG4 & 0xF00u) == 0x200u && (RKG_VID_SUB_FMT_H263 & 0xF00u) == 0x200u &&
                      (RKG_VID_SUB_FMT_MPEG2 & 0xF00u) == 0x200u && (RKG_VID_SUB_FMT_MPEG1 & 0xF00u) == 0x200u &&
                      (RKG_VID_SUB_FMT_VP8 & 0xF00u) == 0x200u && RKG_VID_SUB_FMT_JPEG == 0x300u &&
                      RKG_VID_SUB_FMT_MPEG4 > RKG_VID_SUB_FMT_H265E,
                      "VDPU121 formats are 0x2xx, JPEG is 0x300, all above the encoder ones");
// 节点名：五个串各 7 个字符加结尾的 0，宽字符与窄字符的一份长度相同
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_VDPU381) == 8u && sizeof(RKG_VID_NODE_NAME_STR_VDPU981) == 8u &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU580) == 8u && sizeof(RKG_VID_NODE_NAME_STR_VDPU121) == 8u &&
                      sizeof(RKG_VID_NODE_NAME_STR_RKJPEGD) == 8u, "node names are 7 characters");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_VDPU381_W) == 8u * sizeof(RKG_VID_NODE_NAME_STR_VDPU381_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_VDPU981_W) == 8u * sizeof(RKG_VID_NODE_NAME_STR_VDPU981_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU580_W) == 8u * sizeof(RKG_VID_NODE_NAME_STR_VEPU580_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_VDPU121_W) == 8u * sizeof(RKG_VID_NODE_NAME_STR_VDPU121_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_RKJPEGD_W) == 8u * sizeof(RKG_VID_NODE_NAME_STR_RKJPEGD_W[0]),
                      "wide node names are 7 characters");
// VEPU121 的单元号不与已有五个单元重叠；格式号低 4 位与硬件 JPEG 格式码一致，条目上限不超过编码写表的容量
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_UNIT_VEPU121 == 6u && RKG_VID_SUB_UNIT_VEPU121 != RKG_VID_SUB_UNIT_VDPU381 &&
                      RKG_VID_SUB_UNIT_VEPU121 != RKG_VID_SUB_UNIT_VDPU981 &&
                      RKG_VID_SUB_UNIT_VEPU121 != RKG_VID_SUB_UNIT_VEPU580 &&
                      RKG_VID_SUB_UNIT_VEPU121 != RKG_VID_SUB_UNIT_VDPU121 &&
                      RKG_VID_SUB_UNIT_VEPU121 != RKG_VID_SUB_UNIT_RKJPEGD, "unit 6 differs from units 1 through 5");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_FMT_JPEGE == 0x402u && RKG_VID_SUB_FMT_JPEGE > RKG_VID_SUB_FMT_JPEG &&
                      (RKG_VID_SUB_FMT_JPEGE & 0xFu) == 2u, "JPEG encoder format 0x402 has hardware format code 2");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_MAX_ENTRIES_VEPU121 == 384u &&
                      RKG_VID_SUB_MAX_ENTRIES_VEPU121 <= RKG_VID_SUB_MAX_ENTRIES_VEPU580,
                      "unit 6 has at most 384 entries and fits the encoder write table");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_VEPU121_0) == 10u &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU121_1) == 10u &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU121_2) == 10u &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU121_3) == 10u, "VEPU121 node names are 9 characters");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_VEPU121_0_W) == 10u * sizeof(RKG_VID_NODE_NAME_STR_VEPU121_0_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU121_1_W) == 10u * sizeof(RKG_VID_NODE_NAME_STR_VEPU121_1_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU121_2_W) == 10u * sizeof(RKG_VID_NODE_NAME_STR_VEPU121_2_W[0]) &&
                      sizeof(RKG_VID_NODE_NAME_STR_VEPU121_3_W) == 10u * sizeof(RKG_VID_NODE_NAME_STR_VEPU121_3_W[0]),
                      "wide VEPU121 node names are 9 characters");
// RGA3 的单元号与格式号：单元 7 不与单元 1～6 重叠；格式号 0x500 大于所有已有格式号（最高的是编码的 0x402）；
//   节点名 4 个字符加结尾的 0，宽字符与窄字符的一份长度相同
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_UNIT_RGA3 == 7u && RKG_VID_SUB_UNIT_RGA3 != RKG_VID_SUB_UNIT_VDPU381 &&
                      RKG_VID_SUB_UNIT_RGA3 != RKG_VID_SUB_UNIT_VDPU981 &&
                      RKG_VID_SUB_UNIT_RGA3 != RKG_VID_SUB_UNIT_VEPU580 &&
                      RKG_VID_SUB_UNIT_RGA3 != RKG_VID_SUB_UNIT_VDPU121 &&
                      RKG_VID_SUB_UNIT_RGA3 != RKG_VID_SUB_UNIT_RKJPEGD &&
                      RKG_VID_SUB_UNIT_RGA3 != RKG_VID_SUB_UNIT_VEPU121, "unit 7 differs from units 1 through 6");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_FMT_RGA3 == 0x500u && RKG_VID_SUB_FMT_RGA3 > RKG_VID_SUB_FMT_JPEGE,
                      "RGA3 format 0x500 is above the JPEG encoder format 0x402");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_RGA3) == 5u, "the RGA3 node name is 4 characters");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_RGA3_W) == 5u * sizeof(RKG_VID_NODE_NAME_STR_RGA3_W[0]),
                      "the wide RGA3 node name is 4 characters");
// IEP2 的单元号与格式号：单元 8 不与单元 1～7 重叠；格式号 0x600 大于 RGA3 的 0x500；节点名 4 个字符加结尾的 0，
//   宽字符与窄字符的一份长度相同
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_UNIT_IEP2 == 8u && RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_VDPU381 &&
                      RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_VDPU981 &&
                      RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_VEPU580 &&
                      RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_VDPU121 &&
                      RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_RKJPEGD &&
                      RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_VEPU121 &&
                      RKG_VID_SUB_UNIT_IEP2 != RKG_VID_SUB_UNIT_RGA3, "unit 8 differs from units 1 through 7");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_FMT_IEP2 == 0x600u && RKG_VID_SUB_FMT_IEP2 > RKG_VID_SUB_FMT_RGA3,
                      "the IEP2 format 0x600 is above the RGA3 format 0x500");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_IEP2) == 5u, "the IEP2 node name is 4 characters");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_NODE_NAME_STR_IEP2_W) == 5u * sizeof(RKG_VID_NODE_NAME_STR_IEP2_W[0]),
                      "the wide IEP2 node name is 4 characters");

// 两个 magic 的取值（MSVC/clang 多字符常量 = 大端书写、小端存放，与 §7～§18 同款）。
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC == 0x564B4752, "'VKGR' multi-char value");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC == 0x574B4752, "'WKGR' multi-char value");
// 与现有六个魔数两两不等，且两者互不相等：误用会立刻被拒绝，不会把视频上下文当成 3D 上下文。
// 六个旧值的互不相等由 §7～§18 的各自断言与取值保证，这里只需核对新增的两个与它们全部不等。
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_QAI_PRIV_MAGIC, "vid ctx magic vs QAI");
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_ALLOC_PRIV_MAGIC, "vid ctx magic vs alloc");
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_CTX_PRIV_MAGIC, "vid ctx magic vs 3D ctx");
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_SUB_PRIV_MAGIC, "vid ctx magic vs 3D sub");
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_SURF_PRIV_MAGIC, "vid ctx magic vs surf");
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_HWQ_PRIV_MAGIC, "vid ctx magic vs hwq");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC != RKG_QAI_PRIV_MAGIC, "vid sub magic vs QAI");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC != RKG_ALLOC_PRIV_MAGIC, "vid sub magic vs alloc");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC != RKG_CTX_PRIV_MAGIC, "vid sub magic vs 3D ctx");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC != RKG_SUB_PRIV_MAGIC, "vid sub magic vs 3D sub");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC != RKG_SURF_PRIV_MAGIC, "vid sub magic vs surf");
RKGPU_W_STATIC_ASSERT(RKG_VID_SUB_PRIV_MAGIC != RKG_HWQ_PRIV_MAGIC, "vid sub magic vs hwq");
RKGPU_W_STATIC_ASSERT(RKG_VID_CTX_PRIV_MAGIC != RKG_VID_SUB_PRIV_MAGIC, "vid ctx magic != vid sub magic");

// =====================================================================================================================
// 21.1 编码作业的结果读回：Escape 0xE0A VIDEO_ENC_RESULT 的入参、出参与结果环的纯函数。
//      码流长度只在编码核的状态段里（0x4000），作业判为完成或失败时由 DPC 读回；用户态（探针与第三段的 MFT）
//      按提交时写在 RKG_VID_SUB_ENC_PRIV.UserSeq 的用户序号取一次。驱动给每个编码上下文留一个 16 项的环，满了覆盖
//      最旧的一项：多帧在途时，用户态在 16 帧之内取走每一帧的结果。读回点、字段语义与"没有读"的判据见
//      docs/video/encode/kernel/reference.md 与 docs/video/engine/jobs/reference.md。
//      · 版本 2 起按用户序号取：入参是 16 字节（只发 8 字节栅栏号的旧调用方由分发层按入参长度拒绝），出参的
//        UserSeq 占了版本 1 的两个保留字。Fence 仍是系统给的提交栅栏号，只为与日志对照。
//      · 版本 3 在版本 2 的 64 字节之后追加 0x4100～0x411C 的八个分块计数（帧间与帧内的各级编码单元数，原值，
//        由用户态的库按有效位取掩码），共 96 字节。0xE0A 的最小出参仍是 64 字节（RKGPU_VIDEO_ENC_RESULT_V2_SIZE）：
//        出参容量不小于 96 时写版本 3，64～95 时写版本 2 的 64 字节，按 64 字节取结果的调用方不受影响。
//      · 状态段的寄存器：0x4000 本次写出的码流字节数、0x4004 [7:0] 字节数高 8 位与 [31:16] SSE 低 16 位、
//        0x4008 SSE 高 32 位、0x400C QP 和、0x4020 编码状态、0x402C 码流写指针（bit0 溢出、[30:3] 地址）、
//        0x4030 总线状态、0x4034 片数；0x4100～0x411C 是八个分块计数（版本 3）。连同 0x02C 的十位一起存。
//      · 出参在任何结果下都按已读到的寄存器填写；ReadOk 为 0 时这十七个读数（Status 与十六个状态段寄存器）都为 0
//        （当时编码没有上电，或窗口没有映射，一笔寄存器都没有读）。
//      · Verdict 的取值与驱动内部的判定结果同一个数（video_calc.h 的 RKG_VID_JOB_*）：1 完成、2 失败（错误位、
//        码流溢出、复位中止）、3 超时（硬件看门狗、软件 2 秒、页错误之后由看门狗结束）、4 页错误。4 与驱动的
//        RKG_VID_JOB_FAULT 同数，但作业遇到页错误时按超时上报（DPC 等看门狗结束才收尾），因此现在写进环的是 3。
//      · 结果环的三个纯函数放在本头：驱动与主机单测走同一份实现（与 §6.2 的做法相同）。环本身（数组、游标、
//        锁与槽位）在驱动里，本头给"填一项"、"写入一项"、"按用户序号查找"，以及 Escape 的定位链判定。
// =====================================================================================================================

#define RKGPU_VIDEO_ENC_RESULT_VERSION  3u           // 出参的结构版本（2 = 按用户序号取；3 = 追加八个分块计数）
#define RKGPU_VIDEO_ENC_RESULT_V2_SIZE  64u          // 版本 2 的出参字节数，也是 0xE0A 的最小出参（按旧版面取的调用方）
#define RKGPU_VIDEO_ENC_RESULT_SIZE     96u          // 版本 3 的出参字节数（前 64 字节同版本 2）
#define RKGPU_VENC_RESULT_RING          16u          // 每个编码上下文的结果环长度（满了覆盖最旧的一项）

// Verdict 的取值：与 video_calc.h 的 RKG_VID_JOB_* 逐个数相同（驱动里用 C_ASSERT 锁住）
#define RKGPU_VID_ENC_RD_NONE       0u               // 还没有判定结果（不写进环）
#define RKGPU_VID_ENC_RD_DONE       1u               // 完成
#define RKGPU_VID_ENC_RD_FAIL       2u               // 失败：错误位、码流溢出、复位中止
#define RKGPU_VID_ENC_RD_TIMEOUT    3u               // 硬件看门狗或软件超时结束（页错误之后由看门狗结束也记 3）
#define RKGPU_VID_ENC_RD_FAULT      4u               // 页错误（同 RKG_VID_JOB_FAULT；现在的收尾路径不写这个数）

// 一项结果的全部读数：驱动按这个次序读寄存器，RkgpuVencResultFill 按这个次序填出参。前九个是状态段与 0x02C
//   （版本 2 的版面），后八个是 0x4100～0x411C 的分块计数（版本 3 追加的版面）
#define RKGPU_VENC_RAW_COUNT        17u
#define RKGPU_VENC_RAW_STATUS       0u               // 0x02C
#define RKGPU_VENC_RAW_BSBYTES      1u               // 0x4000
#define RKGPU_VENC_RAW_BSHIGH       2u               // 0x4004
#define RKGPU_VENC_RAW_SSELOW       3u               // 0x4008
#define RKGPU_VENC_RAW_QPSUM        4u               // 0x400C
#define RKGPU_VENC_RAW_ENCSTATE     5u               // 0x4020
#define RKGPU_VENC_RAW_BSPTR        6u               // 0x402C
#define RKGPU_VENC_RAW_BUSSTAT      7u               // 0x4030
#define RKGPU_VENC_RAW_SLICES       8u               // 0x4034
#define RKGPU_VENC_RAW_PNUM_P64     9u               // 0x4100 帧间的 64×64 编码单元数（有效位 [16:0]）
#define RKGPU_VENC_RAW_PNUM_P32     10u              // 0x4104 帧间的 32×32（有效位 [18:0]）
#define RKGPU_VENC_RAW_PNUM_P16     11u              // 0x4108 帧间的 16×16（有效位 [20:0]）
#define RKGPU_VENC_RAW_PNUM_P8      12u              // 0x410C 帧间的 8×8（有效位 [22:0]）
#define RKGPU_VENC_RAW_PNUM_I32     13u              // 0x4110 帧内的 32×32（有效位 [18:0]）
#define RKGPU_VENC_RAW_PNUM_I16     14u              // 0x4114 帧内的 16×16（有效位 [20:0]）
#define RKGPU_VENC_RAW_PNUM_I8      15u              // 0x4118 帧内的 8×8（有效位 [22:0]）
#define RKGPU_VENC_RAW_PNUM_I4      16u              // 0x411C 以 4×4 划分的 8×8（有效位 [22:0]）

#pragma pack(push, 8)
// 入参：用户序号（提交时写在 RKG_VID_SUB_ENC_PRIV.UserSeq 的那个数）。reserved 调用方填 0，驱动不核。
typedef struct rkgpu_esc_video_enc_result_in {
  uint64_t seq;                  // 0 要取的作业的用户序号；0 返回 STATUS_INVALID_PARAMETER（0 表示提交时不取结果）
  uint64_t reserved;             // 8 填 0
} rkgpu_esc_video_enc_result_in; // 16

// 出参：结果环里与入参用户序号相同的那一项。
typedef struct rkgpu_video_enc_result {
  uint32_t Size;                 //  0 sizeof(rkgpu_video_enc_result)
  uint32_t Version;              //  4 RKGPU_VIDEO_ENC_RESULT_VERSION
  uint32_t Fence;                //  8 作业的提交栅栏号（系统给的，只为与日志对照）
  uint32_t Verdict;              // 12 RKGPU_VID_ENC_RD_*（与 RKG_VID_JOB_* 同数）
  uint32_t Status;               // 16 0x02C 的读数（十位：完成、链表节点、安全清除、片完成、溢出、总线写满、
                                 //    写总线错、读总线错、看门狗、链表错）
  uint32_t BsBytes;              // 20 0x4000 本次写出的码流字节数（不含软件写在开头的参数集）
  uint32_t BsHigh;               // 24 0x4004 的原值（[7:0] 字节数高 8 位、[31:16] SSE 低 16 位）
  uint32_t SseLow;               // 28 0x4008 的原值（SSE 高 32 位）
  uint32_t QpSum;                // 32 0x400C 的原值（QP 和）
  uint32_t EncState;             // 36 0x4020 的原值（编码状态）
  uint32_t BsPtr;                // 40 0x402C 的原值（码流写指针，bit0 溢出、[30:3] 地址）
  uint32_t BusStatus;            // 44 0x4030 的原值（总线状态）
  uint32_t Slices;               // 48 0x4034 的原值（片数）
  uint32_t ReadOk;               // 52 1 = 上面八个寄存器与 0x02C 都读到了；0 = 没有读（编码没有上电或窗口没有映射）
  uint64_t UserSeq;              // 56 提交时的用户序号（RKG_VID_SUB_ENC_PRIV.UserSeq）
  uint32_t PnumP64;              // 64 0x4100 的原值（帧间 64×64 编码单元数，有效位 [16:0]）
  uint32_t PnumP32;              // 68 0x4104 的原值（帧间 32×32，有效位 [18:0]）
  uint32_t PnumP16;              // 72 0x4108 的原值（帧间 16×16，有效位 [20:0]）
  uint32_t PnumP8;               // 76 0x410C 的原值（帧间 8×8，有效位 [22:0]）
  uint32_t PnumI32;              // 80 0x4110 的原值（帧内 32×32，有效位 [18:0]）
  uint32_t PnumI16;              // 84 0x4114 的原值（帧内 16×16，有效位 [20:0]）
  uint32_t PnumI8;               // 88 0x4118 的原值（帧内 8×8，有效位 [22:0]）
  uint32_t PnumI4;               // 92 0x411C 的原值（以 4×4 划分的 8×8，有效位 [22:0]）
} rkgpu_video_enc_result;        // 96
// 版本 3 追加的八个计数按寄存器原值存，掩码由用户态的库按各字段的有效位取（编码库的统计换算）。
// 单元 6（VEPU121）复用同一结构与版本，字段按它自己的寄存器解释：Status 是 ISR 保存的 0x1B4 原值（含控制位），
//   BsBytes 是内核已除以 8 的 0x0D4（0x0D4 >> 3），BsPtr 是 0x0D4 原值，EncState 是 0x1A0 原值；BsHigh、SseLow、
//   QpSum、BusStatus、Slices 与版本 3 的八个计数恒为 0。单元 3 的十七个读数与上述注释不变。
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_video_enc_result_in) == 16, "rkgpu_esc_video_enc_result_in is 16 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_enc_result) == RKGPU_VIDEO_ENC_RESULT_SIZE, "rkgpu_video_enc_result is 96 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_VIDEO_ENC_RESULT_V2_SIZE == 64u, "the version 2 layout is 64 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_enc_result_in, seq) == 0, "video_enc_result_in.seq at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_enc_result_in, reserved) == 8, "video_enc_result_in.reserved at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, Size) == 0, "video_enc_result.Size at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, Version) == 4, "video_enc_result.Version at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, Fence) == 8, "video_enc_result.Fence at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, Verdict) == 12, "video_enc_result.Verdict at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, Status) == 16, "video_enc_result.Status at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, BsBytes) == 20, "video_enc_result.BsBytes at 20");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, BsHigh) == 24, "video_enc_result.BsHigh at 24");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, SseLow) == 28, "video_enc_result.SseLow at 28");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, QpSum) == 32, "video_enc_result.QpSum at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, EncState) == 36, "video_enc_result.EncState at 36");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, BsPtr) == 40, "video_enc_result.BsPtr at 40");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, BusStatus) == 44, "video_enc_result.BusStatus at 44");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, Slices) == 48, "video_enc_result.Slices at 48");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, ReadOk) == 52, "video_enc_result.ReadOk at 52");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, UserSeq) == 56, "video_enc_result.UserSeq at 56");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumP64) == 64, "video_enc_result.PnumP64 at 64");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumP32) == 68, "video_enc_result.PnumP32 at 68");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumP16) == 72, "video_enc_result.PnumP16 at 72");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumP8) == 76, "video_enc_result.PnumP8 at 76");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumI32) == 80, "video_enc_result.PnumI32 at 80");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumI16) == 84, "video_enc_result.PnumI16 at 84");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumI8) == 88, "video_enc_result.PnumI8 at 88");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_enc_result, PnumI4) == 92, "video_enc_result.PnumI4 at 92");
RKGPU_W_STATIC_ASSERT(RKGPU_VENC_RESULT_RING == 16u, "the result ring holds 16 items");
RKGPU_W_STATIC_ASSERT(RKGPU_VENC_RAW_COUNT == 17u, "one result carries seventeen register readings");

// 填一项结果：Size、Version、Fence、Verdict 恒填；ReadOk 为真时按 RKGPU_VENC_RAW_* 的次序从 Raw 取十七个读数并把
//   ReadOk 置 1，为假时这十七个数为 0、ReadOk 为 0（Raw 这时不看，可以是 NULL）。UserSeq 填 0：用户序号属于作业，
//   在写进环时由 RkgpuVencResultRingPut 填。
//   驱动读寄存器在 video_venc_hw.c 的 RkgVidVencResultSnap，填这一项在本函数；主机单测按真实读数直接调用它。
static __inline void
RkgpuVencResultFill (rkgpu_video_enc_result *Out, uint32_t Fence, uint32_t Verdict, uint32_t ReadOk,
                     const uint32_t *Raw)
{
  Out->Size = (uint32_t)sizeof(*Out);
  Out->Version = RKGPU_VIDEO_ENC_RESULT_VERSION;
  Out->Fence = Fence;
  Out->Verdict = Verdict;
  if ((ReadOk != 0u) && (Raw != NULL)) {
    Out->Status    = Raw[RKGPU_VENC_RAW_STATUS];
    Out->BsBytes   = Raw[RKGPU_VENC_RAW_BSBYTES];
    Out->BsHigh    = Raw[RKGPU_VENC_RAW_BSHIGH];
    Out->SseLow    = Raw[RKGPU_VENC_RAW_SSELOW];
    Out->QpSum     = Raw[RKGPU_VENC_RAW_QPSUM];
    Out->EncState  = Raw[RKGPU_VENC_RAW_ENCSTATE];
    Out->BsPtr     = Raw[RKGPU_VENC_RAW_BSPTR];
    Out->BusStatus = Raw[RKGPU_VENC_RAW_BUSSTAT];
    Out->Slices    = Raw[RKGPU_VENC_RAW_SLICES];
    Out->PnumP64   = Raw[RKGPU_VENC_RAW_PNUM_P64];
    Out->PnumP32   = Raw[RKGPU_VENC_RAW_PNUM_P32];
    Out->PnumP16   = Raw[RKGPU_VENC_RAW_PNUM_P16];
    Out->PnumP8    = Raw[RKGPU_VENC_RAW_PNUM_P8];
    Out->PnumI32   = Raw[RKGPU_VENC_RAW_PNUM_I32];
    Out->PnumI16   = Raw[RKGPU_VENC_RAW_PNUM_I16];
    Out->PnumI8    = Raw[RKGPU_VENC_RAW_PNUM_I8];
    Out->PnumI4    = Raw[RKGPU_VENC_RAW_PNUM_I4];
    Out->ReadOk    = 1u;
  } else {
    Out->Status    = 0u;
    Out->BsBytes   = 0u;
    Out->BsHigh    = 0u;
    Out->SseLow    = 0u;
    Out->QpSum     = 0u;
    Out->EncState  = 0u;
    Out->BsPtr     = 0u;
    Out->BusStatus = 0u;
    Out->Slices    = 0u;
    Out->PnumP64   = 0u;
    Out->PnumP32   = 0u;
    Out->PnumP16   = 0u;
    Out->PnumP8    = 0u;
    Out->PnumI32   = 0u;
    Out->PnumI16   = 0u;
    Out->PnumI8    = 0u;
    Out->PnumI4    = 0u;
    Out->ReadOk    = 0u;
  }
  Out->UserSeq = 0u;
}

// 把一项结果按出参容量交给 0xE0A 的调用方：容量不小于 96 字节时拷整项（版本 3），64～95 字节时只拷版本 2 的
//   前 64 字节、并把拷出的 Size 改为 64、Version 改为 2。返回拷出的字节数。
//   Cap 由分发层按最小出参 64 核过（RKGPU_VIDEO_ENC_RESULT_V2_SIZE），因此不小于 64；容量更小时这里一个字节都不写、
//   返回 0。按 64 字节取结果的调用方（探针、硬件 MFT 与现有的 kmod）取得的字节与版本 2 时逐字节相同。
static __inline uint32_t
RkgpuVencResultEscOut (void *Dst, uint32_t Cap, const rkgpu_video_enc_result *Item)
{
  rkgpu_video_enc_result  Tmp;
  const uint8_t          *Src = (const uint8_t *)&Tmp;
  uint8_t                *Out = (uint8_t *)Dst;
  uint32_t                N;

  Tmp = *Item;
  if (Cap >= (uint32_t)sizeof(Tmp)) {
    *((rkgpu_video_enc_result *)Dst) = Tmp;
    return (uint32_t)sizeof(Tmp);
  }
  if (Cap < RKGPU_VIDEO_ENC_RESULT_V2_SIZE) {
    return 0u;
  }
  Tmp.Size = RKGPU_VIDEO_ENC_RESULT_V2_SIZE;
  Tmp.Version = 2u;
  for (N = 0u; N < RKGPU_VIDEO_ENC_RESULT_V2_SIZE; N++) {
    Out[N] = Src[N];
  }
  return RKGPU_VIDEO_ENC_RESULT_V2_SIZE;
}

// Escape 0xE0A 与 0xE0B 共用的定位链原因码：四个判定按固定次序执行，遇到第一个不通过即返回。
#define RKGPU_VENC_ESC_OK      0u   // 受理：按用户序号查询该上下文的结果环
#define RKGPU_VENC_ESC_CTX     1u   // 未传入 hContext、句柄魔数不符、或上下文不属于该设备
#define RKGPU_VENC_ESC_VIDEO   2u   // 不是视频上下文
#define RKGPU_VENC_ESC_UNIT    3u   // 上下文所属单元不属于本 Escape 对应的类别
#define RKGPU_VENC_ESC_SEQ     4u   // 用户序号为 0（提交时不读取结果）
#define RKGPU_VENC_ESC_COUNT   5u

// 判定结果读返回 Escape 的上下文与序号是否合法；任意 IRQL 无锁纯函数；返回 RKGPU_VENC_ESC_* 原因码。
static __inline uint32_t
RkgpuVidResultEscWhy (uint32_t CtxOk, uint32_t Video, uint32_t UnitOk, uint64_t Seq)
{
  if (CtxOk == 0u) {
    return RKGPU_VENC_ESC_CTX;
  }
  if (Video == 0u) {
    return RKGPU_VENC_ESC_VIDEO;
  }
  if (UnitOk == 0u) {
    return RKGPU_VENC_ESC_UNIT;
  }
  if (Seq == 0u) {
    return RKGPU_VENC_ESC_SEQ;
  }
  return RKGPU_VENC_ESC_OK;
}

// 判定 Escape 0xE0A 的上下文（单元 3/6）与序号是否合法；任意 IRQL 无锁纯函数；返回 RKGPU_VENC_ESC_* 原因码。
static __inline uint32_t
RkgpuVencResultEscWhy (uint32_t CtxOk, uint32_t Video, uint32_t Unit, uint64_t Seq)
{
  return RkgpuVidResultEscWhy(CtxOk, Video, RkgpuVidIsEncUnit(Unit), Seq);
}

// 推进 16 项结果环的写入游标；任意 IRQL 无锁纯函数；SlotOut 输出本次写入槽位，返回 1 表示覆盖了最旧项，0 表示未覆盖。
static __inline uint32_t
RkgpuVidResultRingPutSlot (uint32_t *Head, uint32_t *Count, uint32_t *SlotOut)
{
  uint32_t Ring = (uint32_t)RKGPU_VENC_RESULT_RING;
  uint32_t Slot = (*Head < Ring) ? *Head : (*Head % Ring);
  uint32_t Over = (*Count >= Ring) ? 1u : 0u;

  *SlotOut = Slot;
  *Head = (Slot + 1u) % Ring;
  if (*Count < Ring) {
    (*Count)++;
  } else {
    *Count = Ring;
  }
  return Over;
}

// 夹紧结果环的游标与已写入项数以供逆序扫描；任意 IRQL 无锁纯函数；返回可扫描的有效项数（0～16），HeadInOut 输出合法头下标。
static __inline uint32_t
RkgpuVidResultRingClamp (uint32_t *HeadInOut, uint32_t Count)
{
  uint32_t Ring = (uint32_t)RKGPU_VENC_RESULT_RING;

  if (Count > Ring) {
    Count = Ring;
  }
  if (*HeadInOut >= Ring) {
    *HeadInOut %= Ring;
  }
  return Count;
}

// 计算结果环从最新项往前第 N 项（0 为最新写入项）的槽位下标；任意 IRQL 无锁纯函数；返回 0～15 的槽位下标。
static __inline uint32_t
RkgpuVidResultRingBackSlot (uint32_t Head, uint32_t N)
{
  uint32_t Ring = (uint32_t)RKGPU_VENC_RESULT_RING;

  return (Head + Ring - 1u - N) % Ring;
}

// 向编码结果环写入一项并推进游标；任意 IRQL 无锁纯函数；返回 1 表示环已满且覆盖了最旧项，0 表示未覆盖。
static __inline uint32_t
RkgpuVencResultRingPut (rkgpu_video_enc_result *Ent, uint32_t *Head, uint32_t *Count, uint64_t UserSeq,
                        const rkgpu_video_enc_result *Item)
{
  uint32_t Slot = 0u;
  uint32_t Over = RkgpuVidResultRingPutSlot(Head, Count, &Slot);

  Ent[Slot] = *Item;
  Ent[Slot].UserSeq = UserSeq;
  return Over;
}

// 按用户序号从最新项往前查找编码结果环；任意 IRQL 无锁纯函数；返回 1 表示命中并写出 Out，0 表示未命中且不改 Out。
static __inline uint32_t
RkgpuVencResultRingFind (const rkgpu_video_enc_result *Ent, uint32_t Head, uint32_t Count, uint64_t UserSeq,
                         rkgpu_video_enc_result *Out)
{
  uint32_t N;

  Count = RkgpuVidResultRingClamp(&Head, Count);
  for (N = 0u; N < Count; N++) {
    uint32_t Ix = RkgpuVidResultRingBackSlot(Head, N);

    if (Ent[Ix].UserSeq == UserSeq) {
      if (Out != NULL) {
        *Out = Ent[Ix];
      }
      return 1u;
    }
  }
  return 0u;
}

// =====================================================================================================================
// 21.2 解码作业的结果读回：Escape 0xE0B VIDEO_DEC_RESULT 的入参、出参与结果环纯函数。
//      用于向用户态（如 D3D12 视频解码统计查询）提供每一帧解码作业的完成判定与硬件状态读数。
//      解码节点（单元 1 VDPU381、单元 2 VDPU981、单元 4 VDPU121、单元 5 rkjpegd）的提交私有数据为 3096 字节
//      （RKG_VID_SUB_DEC_PRIV）且 UserSeq 非 0 时，内核在判定之后、上报栅栏完成之前将结果写入所属解码上下文的 16 项结果环；
//      提交私有数据为 3088 字节（不包含 UserSeq）或 UserSeq 为 0 时不写入结果环。
//      环满覆盖、逆序查找与 Escape 定位链均复用 §21.1 的公共纯函数。
// =====================================================================================================================

#define RKGPU_VIDEO_DEC_RESULT_VERSION  2u                      // 解码结果出参的结构版本（2：加码流错误三个字段）
#define RKGPU_VIDEO_DEC_RESULT_SIZE     56u                     // sizeof(rkgpu_video_dec_result)
#define RKGPU_VDEC_RESULT_RING          RKGPU_VENC_RESULT_RING  // 每个解码上下文的结果环容量（16 项）

// 解码判定结果：与 RKGPU_VID_ENC_RD_* 及驱动内部 RKG_VID_JOB_* 同值，完成、失败、超时、页错误四类分开记录
#define RKGPU_VID_DEC_RD_NONE       RKGPU_VID_ENC_RD_NONE       // 0：无判定（不写入结果环）
#define RKGPU_VID_DEC_RD_DONE       RKGPU_VID_ENC_RD_DONE       // 1：完成
#define RKGPU_VID_DEC_RD_FAIL       RKGPU_VID_ENC_RD_FAIL       // 2：失败（硬件错误位、复位中止、校验或启动失败）
#define RKGPU_VID_DEC_RD_TIMEOUT    RKGPU_VID_ENC_RD_TIMEOUT    // 3：超时（硬件超时位或软件 2 秒超时）
#define RKGPU_VID_DEC_RD_FAULT      RKGPU_VID_ENC_RD_FAULT      // 4：页错误或 IOMMU 总线错

// Escape 0xE0B 的定位链原因码：与 0xE0A 的 RKGPU_VENC_ESC_* 同值
#define RKGPU_VDEC_ESC_OK           RKGPU_VENC_ESC_OK
#define RKGPU_VDEC_ESC_CTX          RKGPU_VENC_ESC_CTX
#define RKGPU_VDEC_ESC_VIDEO        RKGPU_VENC_ESC_VIDEO
#define RKGPU_VDEC_ESC_UNIT         RKGPU_VENC_ESC_UNIT
#define RKGPU_VDEC_ESC_SEQ          RKGPU_VENC_ESC_SEQ
#define RKGPU_VDEC_ESC_COUNT        RKGPU_VENC_ESC_COUNT

// 解码核报告的码流错误（rkgpu_video_dec_result.StreamErr 的位）。只有 VDPU381（单元 1 的两个解码核）有这组读数：
//   作业判定之后、下一个作业启动之前读 0x384～0x39C（reg225～reg231），并取判定所用 0x380（reg224）的 bit6。
//   DETECT、STRMD、COLMV、BUFEMPTY 四位与厂商用户态判"硬件出错"的条件相同（dec_error_sta 与 !dec_rdy_sta 两条已使判定
//   为失败，不在这里）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:930-935]；FRAME（reg225 bit0）
//   与 ERRMBS（出错宏块数非 0）两位不在厂商的条件里，是本驱动另加的。字段位置见厂商头文件 vdpu34x_com.h 中
//   reg224～reg231 的位域定义 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h]。
//   解析寄存器只在内核一处（video_calc.h 的 RkgVidDecStreamErr），用户态只按这些位与 ErrMbs 回答
#define RKGPU_VDEC_SERR_FRAME       0x01u   // reg225 bit0 all_frame_error_flag：整帧出错
#define RKGPU_VDEC_SERR_DETECT      0x02u   // reg225 bit1 strmd_detect_error_flag：码流解析单元检测到错误
#define RKGPU_VDEC_SERR_STRMD       0x04u   // reg226 [27:0] strmd_error_status 非 0：码流解析单元的出错状态
#define RKGPU_VDEC_SERR_COLMV       0x08u   // reg227 [3:0] colmv_error_ref_picidx 非 0：colmv 参考出错
#define RKGPU_VDEC_SERR_BUFEMPTY    0x10u   // reg224 bit6 buf_empty_sta：码流在帧解完之前耗尽
#define RKGPU_VDEC_SERR_ERRMBS      0x20u   // reg231 frame_ctu_err_num 非 0：有出错的宏块

#pragma pack(push, 8)
// Escape 0xE0B 入参：与 0xE0A 同形（16 字节用户序号加保留字）
typedef struct rkgpu_esc_video_dec_result_in {
  uint64_t seq;                  //  0 要查询的解码作业用户序号；0 返回 STATUS_INVALID_PARAMETER
  uint64_t reserved;             //  8 保留，填 0
} rkgpu_esc_video_dec_result_in; // 16 B

// Escape 0xE0B 出参：解码结果环中与入参用户序号匹配的一项及命中标志
typedef struct rkgpu_video_dec_result {
  uint32_t Size;                 //  0 sizeof(rkgpu_video_dec_result) = 56
  uint32_t Version;              //  4 RKGPU_VIDEO_DEC_RESULT_VERSION = 2
  uint32_t Found;                //  8 1 = 在本上下文的结果环中找到该序号；0 = 未找到
  uint32_t Fence;                // 12 作业的提交栅栏号（系统分配，供与日志对照）
  uint32_t Verdict;              // 16 RKGPU_VID_DEC_RD_*（1 完成、2 失败、3 超时、4 页错误）
  uint32_t Status;               // 20 判定所用的单元状态读数（VDPU381 0x380、VDPU981 swreg1、VDPU121 0x4DC、rkjpegd 0x004）
  uint32_t MmuStatus;            // 24 判定所用的 IOMMU 中断状态读数（RK IOMMU INT_STATUS，VDPU981 VSI 0x384）
  uint32_t ReadOk;               // 28 1 = Status/MmuStatus 来自硬件中断判定；0 = 无硬件读数（软件 2 秒超时、复位中止或未执行）
  uint64_t UserSeq;              // 32 提交时的用户序号（RKG_VID_SUB_DEC_PRIV.UserSeq）
  uint32_t ErrRead;              // 40 1 = StreamErr 与 ErrMbs 来自解码核的出错状态字（VDPU381、判定为完成、失败或超时）；
                                 //    0 = 单元没有这组读数、页错误、软件超时、复位中止或未执行（两个字段为 0）
  uint32_t StreamErr;            // 44 RKGPU_VDEC_SERR_* 的组合；0 = 解码核没有报告码流错误
  uint32_t ErrMbs;               // 48 解码核报告的这一帧出错宏块数（VDPU381 reg231，0x39C）
  uint32_t Reserved;             // 52 保留，填 0
} rkgpu_video_dec_result;        // 56 B
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_video_dec_result_in) == 16, "rkgpu_esc_video_dec_result_in is 16 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_dec_result) == RKGPU_VIDEO_DEC_RESULT_SIZE, "rkgpu_video_dec_result is 56 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_dec_result_in, seq) == 0, "video_dec_result_in.seq at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_video_dec_result_in, reserved) == 8, "video_dec_result_in.reserved at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Size) == 0, "video_dec_result.Size at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Version) == 4, "video_dec_result.Version at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Found) == 8, "video_dec_result.Found at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Fence) == 12, "video_dec_result.Fence at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Verdict) == 16, "video_dec_result.Verdict at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Status) == 20, "video_dec_result.Status at 20");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, MmuStatus) == 24, "video_dec_result.MmuStatus at 24");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, ReadOk) == 28, "video_dec_result.ReadOk at 28");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, UserSeq) == 32, "video_dec_result.UserSeq at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, ErrRead) == 40, "video_dec_result.ErrRead at 40");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, StreamErr) == 44, "video_dec_result.StreamErr at 44");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, ErrMbs) == 48, "video_dec_result.ErrMbs at 48");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_dec_result, Reserved) == 52, "video_dec_result.Reserved at 52");
RKGPU_W_STATIC_ASSERT(RKGPU_VDEC_RESULT_RING == 16u, "the decode result ring holds 16 items");
// 解码与编码的结果环共用一块存储（驱动内部的联合体）：解码项不大于编码项，加字段不改变编码一侧的环的大小
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_dec_result) <= sizeof(rkgpu_video_enc_result),
                      "a decode result item is not larger than an encode result item");

// 填写一项解码作业结果（写入环之前调用）；任意 IRQL 无锁纯函数；Out 非空时写入除 UserSeq 外的各字段。
static __inline void
RkgpuVdecResultFill (rkgpu_video_dec_result *Out, uint32_t Fence, uint32_t Verdict, uint32_t ReadOk,
                     uint32_t Status, uint32_t MmuStatus)
{
  if (Out == NULL) {
    return;
  }
  Out->Size      = (uint32_t)sizeof(*Out);
  Out->Version   = RKGPU_VIDEO_DEC_RESULT_VERSION;
  Out->Found     = 1u;
  Out->Fence     = Fence;
  Out->Verdict   = Verdict;
  if (ReadOk != 0u) {
    Out->Status    = Status;
    Out->MmuStatus = MmuStatus;
    Out->ReadOk    = 1u;
  } else {
    Out->Status    = 0u;
    Out->MmuStatus = 0u;
    Out->ReadOk    = 0u;
  }
  Out->UserSeq   = 0u;
  Out->ErrRead   = 0u;              // 码流错误三个字段由内核在有解码核读数时另行填写
  Out->StreamErr = 0u;
  Out->ErrMbs    = 0u;
  Out->Reserved  = 0u;
}

// 判定 Escape 0xE0B 的上下文（单元 1/2/4/5）与序号是否合法；任意 IRQL 无锁纯函数；返回 RKGPU_VDEC_ESC_* 原因码。
static __inline uint32_t
RkgpuVdecResultEscWhy (uint32_t CtxOk, uint32_t Video, uint32_t Unit, uint64_t Seq)
{
  return RkgpuVidResultEscWhy(CtxOk, Video, RkgpuVidIsDecUnit(Unit), Seq);
}

// 向解码结果环写入一项并推进游标；任意 IRQL 无锁纯函数；返回 1 表示环已满且覆盖了最旧项，0 表示未覆盖。
static __inline uint32_t
RkgpuVdecResultRingPut (rkgpu_video_dec_result *Ent, uint32_t *Head, uint32_t *Count, uint64_t UserSeq,
                        const rkgpu_video_dec_result *Item)
{
  uint32_t Slot = 0u;
  uint32_t Over = RkgpuVidResultRingPutSlot(Head, Count, &Slot);

  Ent[Slot] = *Item;
  Ent[Slot].Found = 1u;
  Ent[Slot].UserSeq = UserSeq;
  return Over;
}

// 按用户序号从最新项往前查找解码结果环；任意 IRQL 无锁纯函数；返回 1 表示命中并写出 Out（Found=1），
//   0 表示未命中（Out 非空时仅将 Found 清 0，不覆盖调用方其余字段，或者调用方预先初始化未命中头）。
static __inline uint32_t
RkgpuVdecResultRingFind (const rkgpu_video_dec_result *Ent, uint32_t Head, uint32_t Count, uint64_t UserSeq,
                         rkgpu_video_dec_result *Out)
{
  uint32_t N;

  Count = RkgpuVidResultRingClamp(&Head, Count);
  for (N = 0u; N < Count; N++) {
    uint32_t Ix = RkgpuVidResultRingBackSlot(Head, N);

    if (Ent[Ix].UserSeq == UserSeq) {
      if (Out != NULL) {
        *Out = Ent[Ix];
        Out->Found = 1u;
      }
      return 1u;
    }
  }
  if (Out != NULL) {
    Out->Found = 0u;
  }
  return 0u;
}

// =====================================================================================================================
// 21.3 IEP2（去隔行）作业的检测结果读回：Escape 0xE0C VIDEO_IEP_RESULT 的入参、出参与结果环纯函数。
//      每个 IEP2 作业结束时，内核（DPC）读回检测寄存器：场序与下拉判定的十四个统计、OSD 区的位置与运动向量直方。
//      用户态按提交时写在 RKG_VID_SUB_ENC_PRIV.UserSeq 的用户序号取一次（单元 8 的提交私有数据与编码共用一份）：
//      自适应去隔行与下拉检测都要用到这些读数。
//      · 入参与 0xE0A 同形（16 字节，用户序号与保留字），出参是一整项 264 字节的寄存器原值；定位链、环满覆盖与逆序
//        查找复用 §21.1 的公共纯函数，每个 IEP2 上下文一个 16 项的环。
//      · 寄存器原值存放，内核不拆位、不换算：Dect[14] 是 0x400～0x434；其中 Dect[10] 是 0x428 的 OSD 区数。
//        Osd[16] 是区 i 的两个寄存器 0x440 + 8i 与 0x444 + 8i（i 小于 min(区数, 8)），其余为 0。
//        MvHist[28] 是 0x480～0x4EC，每个字两个 16 位箱（低半是偶数箱、高半是奇数箱）。
//      · ReadOk 为 0 时 Status 与三个数组都为 0：当时 IEP2 没有上电、窗口没有映射，或作业没有执行（一笔寄存器都没有读）。
//        ReadOk 为 1 时 Status 是 ISR 认领中断时存下的 INT_STS 原值（ISR 清源之后读不回）。
//      · Verdict 的取值与 RKGPU_VID_ENC_RD_* 同数（1 完成、2 失败、3 超时、4 页错误）。
//      [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:698-760]
//      [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h（RO_PD_TCNT～RO_MV_HIST_BIN 的偏移）]
// =====================================================================================================================

#define RKGPU_VIDEO_IEP_RESULT_VERSION  1u                      // IEP2 结果出参的结构版本
#define RKGPU_VIDEO_IEP_RESULT_SIZE     264u                    // sizeof(rkgpu_video_iep_result)
#define RKGPU_VIEP_RESULT_RING          16u                     // 每个 IEP2 上下文的结果环长度（满了覆盖最旧的一项）

// 一项结果的读数分组（驱动按这个次序读寄存器，RkgpuViepResultFill 按同一分组填出参）
#define RKGPU_VIEP_DECT_COUNT           14u                     // 0x400～0x434，其中 [10] 是 0x428 的 OSD 区数
#define RKGPU_VIEP_OSD_COUNT            16u                     // 8 个区的 X、Y 两个寄存器
#define RKGPU_VIEP_OSD_AREAS            8u                      // 硬件最多报 8 个区；超过时只读前 8 个（厂商的数组也是 8 个）
#define RKGPU_VIEP_MV_COUNT             28u                     // 0x480～0x4EC，每个字两个 16 位箱

// IEP2 判定结果：与 RKGPU_VID_ENC_RD_* 及驱动内部 RKG_VID_JOB_* 同值
#define RKGPU_VID_IEP_RD_NONE           RKGPU_VID_ENC_RD_NONE   // 0：无判定（不写入结果环）
#define RKGPU_VID_IEP_RD_DONE           RKGPU_VID_ENC_RD_DONE   // 1：完成
#define RKGPU_VID_IEP_RD_FAIL           RKGPU_VID_ENC_RD_FAIL   // 2：失败（总线错、启动失败、复位中止）
#define RKGPU_VID_IEP_RD_TIMEOUT        RKGPU_VID_ENC_RD_TIMEOUT // 3：超时（硬件超时位或软件 2 秒超时）
#define RKGPU_VID_IEP_RD_FAULT          RKGPU_VID_ENC_RD_FAULT  // 4：页错误或 IOMMU 总线错

// Escape 0xE0C 的定位链原因码：与 0xE0A 的 RKGPU_VENC_ESC_* 同值
#define RKGPU_VIEP_ESC_OK               RKGPU_VENC_ESC_OK
#define RKGPU_VIEP_ESC_CTX              RKGPU_VENC_ESC_CTX
#define RKGPU_VIEP_ESC_VIDEO            RKGPU_VENC_ESC_VIDEO
#define RKGPU_VIEP_ESC_UNIT             RKGPU_VENC_ESC_UNIT
#define RKGPU_VIEP_ESC_SEQ              RKGPU_VENC_ESC_SEQ
#define RKGPU_VIEP_ESC_COUNT            RKGPU_VENC_ESC_COUNT

#pragma pack(push, 8)
// Escape 0xE0C 出参：IEP2 结果环里与入参用户序号相同的那一项（寄存器原值）。
typedef struct rkgpu_video_iep_result {
  uint32_t Size;                 //   0 sizeof(rkgpu_video_iep_result) = 264
  uint32_t Version;              //   4 RKGPU_VIDEO_IEP_RESULT_VERSION = 1
  uint32_t Fence;                //   8 作业的提交栅栏号（系统给的，只为与日志对照）
  uint32_t Verdict;              //  12 RKGPU_VID_IEP_RD_*（与 RKG_VID_JOB_* 同数）
  uint32_t Status;               //  16 ISR 认领中断时存下的 INT_STS 原值（0x028）；ReadOk 为 0 时 0
  uint32_t ReadOk;               //  20 1 = 三个数组都读到了；0 = 一笔寄存器都没有读
  uint64_t UserSeq;              //  24 提交时的用户序号（RKG_VID_SUB_ENC_PRIV.UserSeq）
  uint32_t Dect[RKGPU_VIEP_DECT_COUNT];   //  32 0x400～0x434 的原值（[10] = 0x428 的 OSD 区数）
  uint32_t Osd[RKGPU_VIEP_OSD_COUNT];     //  88 区 i 的 0x440 + 8i（[2i]）与 0x444 + 8i（[2i+1]）原值；
                                          //     i 不小于 min(区数, 8) 的项为 0
  uint32_t MvHist[RKGPU_VIEP_MV_COUNT];   // 152 0x480～0x4EC 的原值（每个字两个 16 位箱）
} rkgpu_video_iep_result;        // 264
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_video_iep_result) == RKGPU_VIDEO_IEP_RESULT_SIZE,
                      "rkgpu_video_iep_result is 264 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Size) == 0, "video_iep_result.Size at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Version) == 4, "video_iep_result.Version at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Fence) == 8, "video_iep_result.Fence at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Verdict) == 12, "video_iep_result.Verdict at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Status) == 16, "video_iep_result.Status at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, ReadOk) == 20, "video_iep_result.ReadOk at 20");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, UserSeq) == 24, "video_iep_result.UserSeq at 24");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Dect) == 32, "video_iep_result.Dect at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Osd) == 88, "video_iep_result.Osd at 88");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, MvHist) == 152, "video_iep_result.MvHist at 152");
RKGPU_W_STATIC_ASSERT(RKGPU_VIEP_RESULT_RING == RKGPU_VENC_RESULT_RING,
                      "the IEP2 result ring uses the shared ring helpers: same length as the encode ring");
RKGPU_W_STATIC_ASSERT(RKGPU_VIEP_DECT_COUNT == 14u && RKGPU_VIEP_OSD_COUNT == 16u && RKGPU_VIEP_MV_COUNT == 28u,
                      "one IEP2 result carries 14 detection words, 16 OSD words and 28 motion-vector words");

// 判定单元号是否属于 IEP2（单元 8）；任意 IRQL 无锁纯函数；返回 1 表示是，0 表示否。
static __inline uint32_t
RkgpuVidIsIepUnit (uint32_t Unit)
{
  return (Unit == (uint32_t)RKG_VID_SUB_UNIT_IEP2) ? 1u : 0u;
}

// 一个作业要读的 OSD 寄存器个数（区数 0～8 时是 2 × 区数，超过 8 按 8 算）；任意 IRQL 无锁纯函数。厂商只读前
//   dect_osd_cnt 个区、数组是 8 个，超过 8 的区数按 8 算不越界。
static __inline uint32_t
RkgpuViepOsdReads (uint32_t AreaCount)
{
  uint32_t N = (AreaCount > (uint32_t)RKGPU_VIEP_OSD_AREAS) ? (uint32_t)RKGPU_VIEP_OSD_AREAS : AreaCount;

  return N * 2u;
}

// 填一项 IEP2 结果：Size、Version、Fence、Verdict 恒填；ReadOk 为真时 Status 取参数、Dect 与 MvHist 各取满、
//   Osd 只取 RkgpuViepOsdReads(Dect[10]) 个字并置 1，其余 OSD 项为 0；为假时 Status 与三个数组都为 0、ReadOk 为 0
//   （Dect、Osd 与 MvHist 这时不看，可以是 NULL）。UserSeq 填 0：用户序号属于作业，写进环时由
//   RkgpuViepResultRingPut 填。驱动读寄存器在 video_iep2_hw.c 的 RkgVidIepResultSnap，填这一项在本函数；
//   主机单测按真实读数直接调用它。任意 IRQL 无锁纯函数。
static __inline void
RkgpuViepResultFill (rkgpu_video_iep_result *Out, uint32_t Fence, uint32_t Verdict, uint32_t ReadOk, uint32_t Status,
                     const uint32_t *Dect, const uint32_t *Osd, const uint32_t *MvHist)
{
  uint32_t I;
  uint32_t N;

  if (Out == NULL) {
    return;
  }
  Out->Size = (uint32_t)sizeof(*Out);
  Out->Version = RKGPU_VIDEO_IEP_RESULT_VERSION;
  Out->Fence = Fence;
  Out->Verdict = Verdict;
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_DECT_COUNT; I++) {
    Out->Dect[I] = 0u;
  }
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_OSD_COUNT; I++) {
    Out->Osd[I] = 0u;
  }
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_MV_COUNT; I++) {
    Out->MvHist[I] = 0u;
  }
  if ((ReadOk != 0u) && (Dect != NULL) && (MvHist != NULL)) {
    for (I = 0u; I < (uint32_t)RKGPU_VIEP_DECT_COUNT; I++) {
      Out->Dect[I] = Dect[I];
    }
    N = RkgpuViepOsdReads(Dect[10]);
    if ((Osd != NULL) && (N > (uint32_t)RKGPU_VIEP_OSD_COUNT)) {
      N = (uint32_t)RKGPU_VIEP_OSD_COUNT;
    }
    if (Osd != NULL) {
      for (I = 0u; I < N; I++) {
        Out->Osd[I] = Osd[I];
      }
    }
    for (I = 0u; I < (uint32_t)RKGPU_VIEP_MV_COUNT; I++) {
      Out->MvHist[I] = MvHist[I];
    }
    Out->Status = Status;
    Out->ReadOk = 1u;
  } else {
    Out->Status = 0u;
    Out->ReadOk = 0u;
  }
  Out->UserSeq = 0u;
}

// 判定 Escape 0xE0C 的上下文（单元 8）与序号是否合法；任意 IRQL 无锁纯函数；返回 RKGPU_VIEP_ESC_* 原因码。
static __inline uint32_t
RkgpuViepResultEscWhy (uint32_t CtxOk, uint32_t Video, uint32_t Unit, uint64_t Seq)
{
  return RkgpuVidResultEscWhy(CtxOk, Video, RkgpuVidIsIepUnit(Unit), Seq);
}

// 向 IEP2 结果环写入一项并推进游标；任意 IRQL 无锁纯函数；返回 1 表示环已满且覆盖了最旧项，0 表示未覆盖。
static __inline uint32_t
RkgpuViepResultRingPut (rkgpu_video_iep_result *Ent, uint32_t *Head, uint32_t *Count, uint64_t UserSeq,
                        const rkgpu_video_iep_result *Item)
{
  uint32_t Slot = 0u;
  uint32_t Over = RkgpuVidResultRingPutSlot(Head, Count, &Slot);

  Ent[Slot] = *Item;
  Ent[Slot].UserSeq = UserSeq;
  return Over;
}

// 按用户序号从最新项往前查找 IEP2 结果环；任意 IRQL 无锁纯函数；返回 1 表示命中并写出 Out，0 表示未命中且不改 Out。
static __inline uint32_t
RkgpuViepResultRingFind (const rkgpu_video_iep_result *Ent, uint32_t Head, uint32_t Count, uint64_t UserSeq,
                         rkgpu_video_iep_result *Out)
{
  uint32_t N;

  Count = RkgpuVidResultRingClamp(&Head, Count);
  for (N = 0u; N < Count; N++) {
    uint32_t Ix = RkgpuVidResultRingBackSlot(Head, N);

    if (Ent[Ix].UserSeq == UserSeq) {
      if (Out != NULL) {
        *Out = Ent[Ix];
      }
      return 1u;
    }
  }
  return 0u;
}

