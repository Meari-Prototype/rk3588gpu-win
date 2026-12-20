// gpu0-ssdt.asl：rk3588gpu-win 的 ACPI 节点表（编成 System32\ACPITABL.DAT）。
// 文档：INS-ACPI-GPU
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 表里四个设备：给 rk3588gpu.sys 提供 \_SB.GPU0（RKCP3005），给采集驱动 rk3588hdmirx.sys 提供 \_SB.HRX0（RKCP3008），
// 给连接器驱动 rk3588usbc.sys 提供 \_SB.USBC（RKCP3007；它的子设备 \_SB.USBC.CON0 是连接器，没有 _HID）；
// \_SB.WWS0（PNP0C02，没有本项目的驱动）在开机时由 _INI 拉高 M.2 B 键槽 LTE 模块的三根控制线。
// GPU 温控区 \_TZ.TZG0 与固件 TZ00 共用传感器 \_SB.TADC，封装温度超过 85 °C 时要求 GPU 被动散热。
// 固件没有该设备时，本区没有越限通知；驱动内部的 GPU 通道温控仍有效。两张表都含本区，见文件末尾。
//
// 同一份源文件还编出第二张表（`-D RKG_SSDT_AUDIO`）：在前四个设备之后加音频的四个设备——三个 I2S
// 节点 \_SB.I2H0（RKCP3003，UID 5）、\_SB.I2H1（RKCP3003，UID 6）与 \_SB.I2D0（RKCP3003，UID 4），供社区的
// rk3xi2sbus 与 csaudiork3x 使用；HDMI 接收一侧的音频输入设备 \_SB.HRXA（RKCP3009，UID 0），供本项目的输入
// 音频驱动 rk3588hdmirxaud.sys 使用。缺省编出的表不含这四个设备；驱动包把这张带音频节点的表放成包根
// ACPITABL.DAT，缺省表作为回退用的 ACPITABL-no-audio.DAT。两张表的文件名与用法见 docs/install/acpi/README.md。
/*
 * 来源与取舍：
 *   - 内容取自 RK3588 GPU 上电与时钟的设计草案，去掉三个 External 和 SCPG/SCST/SCGT。
 *     理由：BL31 v1.56 不应答 MBOX0 门铃，误调 \_SB.SCMI 会把 ACPI 拖住几分钟；
 *     第一次加载的表里也不放 External 操作码这个没验证过的因素。
 *     两张表都有温控区 _DEP 使用的 External (\_SB.TADC)，音频表另有 External (\_SB.DMA2) 供四个音频节点的
 *     方法式 _DEP 在条件引用里使用。两处 _DEP 都写成方法：CondRefOf 成立时返回只含该设备的包，否则返回空包；
 *     写成 Package 数据对象时名字在表载入时就要解析，固件没有该设备时整表能否载入没有参考。
 *     GPU0、HRX0、USBC、WWS0 四个设备仍不使用 External 与 _DEP。
 *   - GPU0 只有 _HID/_UID/_CCA/_CRS、两个 OperationRegion（PMU1、CRU，均为常开域）和
 *     PWST/CLKE/CLKD/CKDV/PWON/PWOF。不定义 _STA（缺省 = 存在且启用）、_PS0/_PS3/_INI/_DEP/_RST：
 *     Windows 会在设备进 D0 时自动调用电源方法，等于开机自动上电，违反"开机路径不碰 GPU"。
 *     GPU 温控区 \_TZ.TZG0 只读 TSADC，不要求 GPU 上电；_DEP/_DSM 指向固件温度传感器。
 *   - 这些 ASL 方法是后备/对照：缺省上电由驱动直接写 PMU/CRU；
 *     POWER_IN.Flags 带 RK3588GPU_F_USE_ACPI 时驱动才走 CKDV(5) → CLKE → PWON。同一次上电不混用两种路径。
 *   - 表头：OEM ID "RKCP  "、OEM Table ID "RKGPU   "。install-gpu.ps1 / recover.sh 靠
 *     OEM Table ID 认"我们的表"，改这里要同步改脚本。
 *
 * 编译：tools/build-ssdt.ps1（WSL Ubuntu-24.04 的 iasl 20230628，-we 警告当错误）。
 *       不要用 WDK 的 asl.exe：它会把调用编掉且退出码仍是 0。
 * 安装：tools/install-gpu.ps1 把 ACPITABL.DAT 拷到 System32；要测试签名模式，重启后才加载。
 *       同一时间开发板上只能有一个 ACPITABL.DAT；本表只新增 \_SB.GPU0、\_SB.HRX0、\_SB.USBC（含子设备 CON0）与
 *       \_SB.WWS0，以及 GPU 温控区 \_TZ.TZG0，不重复定义 DSDT 里已有的任何对象（\_TZ 是 ACPI 预定义作用域，
 *       由系统在命名空间初始化时建立；固件的温控区 TZ00 在 \_SB 下，与本区共用传感器）。
 *       显示控制器、两个 HDMI 控制器与两个 PHY 的寄存器窗口也在 GPU0 节点的 _CRS 里。
 *       两张表的文件名、打包与用法见 docs/install/acpi/README.md。
 * 回退：Windows 开不了机时在 Armbian 运行 tools/recover.sh remove-ssdt（把 ACPITABL.DAT 挪出 System32）。
 *
 * 方法约定（驱动和 gpudiag acpi 命令按这个读返回值）：
 *   PWST()     -> 1 = PD_GPU 已上电（PMU BISR_STATUS4 bit1），0 = 断电
 *   CLKE()     -> GATE_CON66 里 bit1/3/4/6/7/8..14 的"门关"位，0 = 全开
 *   CLKD()     -> GATE_CON66 & 0xD2，0xD2 = 四个门都关了
 *   CKDV(div)  -> CLKSEL_CON158 & 0x40FF，期望 = div（div = 5 → GPLL 1188 MHz / 6 = 198 MHz）
 *   PWON()     -> 0 成功；1 上电超时；2 空闲应答超时；3 空闲状态超时（各 10 ms）
 *   PWOF()     -> 0 成功；1 下电超时；2 空闲应答超时；3 空闲状态超时（各 10 ms）
 */
DefinitionBlock ("gpu0-ssdt.aml", "SSDT", 2, "RKCP  ", "RKGPU   ", 1)
{
  // 四个音频设备的 _DEP 在固件 DSDT 有 DMA1 / DMA2 时分别依赖对应控制器（I2H0、I2H1、HRXA 用 DMA2，
  // I2D0/SPDIF_TX2 用 DMA1，驱动要打开 \DosDevices\DMA1 或 \DosDevices\DMA2 取 pl330dma 接口，需要它先启动）。
  // 写法与温控区的 _DEP 相同（方法式与空包的说明见上文"来源与取舍"）；包里的名字是设备对象，因此这张表里要声明
  // External；CondRefOf 探测的 SPD2、I2S5、I2S6 只出现在条件引用里，不声明 External。缺省的表没有这一条。
#ifdef RKG_SSDT_AUDIO
  External (\_SB.DMA1, DeviceObj)
  External (\_SB.DMA2, DeviceObj)
#endif
  // 温控区 TZG0 的温度传感器设备，在固件 DSDT 中。仅在 CondRefOf 成立的分支里引用，固件没有该设备时表正常加载。
  External (\_SB.TADC, DeviceObj)
  Scope (\_SB) {
    // 名字 GPU0 在固件 DSDT 里不存在；注意和 CPU0 只差一个字母。
    Device (GPU0) {
      Name (_HID, "RKCP3005")
      Name (_UID, 0)
      Name (_CCA, 0)                    // 非一致：DT 无 dma-coherent，panthor 选 GPU_COHERENCY_NONE

      // 资源顺序（内存共 23 块，到末块 IEP2 0xFDBB0000）：第 1 块是 GPU 寄存器，随后依次是六块显示窗口——
      // VOP2 主寄存器、HDMI0、HDMI1、PHY0、PHY1、VOP2 Gamma 查找表（第 7 块），第 8 块是 vdec0 的窗口：
      // link、function、cache 三个段与两组 IOMMU；
      // 第 9、10 块是 AV1 的两块窗口：解码器（VDPU981）0xFDC70000/0x800 与它的 VSI IOMMU 0xFDCA0000/0x600，
      // 基址与长度取设备树 av1d 与 av1-iommu 的 reg。第 11～14 块是编码核 0/1 与其两组 IOMMU 的窗口：
      // venc0 0xFDBD0000/0x6000 与 IOMMU 组 0xFDBDF000/0x80，venc1 0xFDBE0000/0x6000 与 IOMMU 组
      // 0xFDBEF000/0x80，基址与长度取设备树 venc0/venc1 与各自 iommu 的 reg（IOMMU 组窗口盖住 +0x00、+0x40 两组）。
      // 第 15 块是 vdec1 的窗口：link、function 两个段与两组 IOMMU（0xFDC48700、0xFDC48740），基址与长度取设备树
      // rkvdec1 与 rkvdec1_mmu 的 reg（主线设备树的 vdec1 基址 0xFDC40000 与本板不符，不采用）。
      // 第 16 块是 VDPU121 的窗口 0xFDB50000/0x1000：同一窗口里有 VEPU2 编码段（+0x000）、VDPU121 解码段（+0x400）、
      // IOMMU（+0x800）与清缓存寄存器（+0xC10）。第 17 块是 rkjpegd 的窗口 0xFDB90000/0x500：寄存器 +0x000～+0x0A4
      // 与 IOMMU +0x480～+0x4BF（设备树 jpegd 的 reg 只有 0x400，它的 IOMMU 落在这之外，所以长度取 0x500）。
      // 第 18 块是 VEPU121 的窗口 0xFDBA0000/0x10000：四个 JPEG 编码核共用一块，核 n 的寄存器组在 +n×0x4000
      // （每组 +0x000～+0x2DC，设备树 reg 长 0x400）、IOMMU 组在 +0x800、清缓存寄存器在 +0xC10；长度取 0x10000
      // 才盖住 +0xC10，末端正好到 IEP 的 0xFDBB0000，不碰。
      // 基址取厂商设备树 vpu、jpegd、jpege 核与各自 iommu 节点的 reg。固件 DSDT 里没有这三块。
      // 第 19 块是 DP0（USB-C 口的 DisplayPort 输出控制器）的窗口 0xFDE50000/0x4000，基址与长度取主线设备树
      // rk3588-base.dtsi 的 dp0 节点（dp@fde50000，reg = <0x0 0xfde50000 0x0 0x4000>）。它不是视频窗口：驱动按
      // 基址与长度认这一块并映射给显示目标 2，不依赖块序号；视频窗口识别把它视为已知块。固件 DSDT 里没有这一块。
      // 第 20 块是 vop_mmu（VOP2 的 IOMMU）的寄存器窗口 0xFDD97E00/0x200：组 0 在 +0x000、组 1 在 +0x100，各 0x100
      // （主线设备树 rk3588-base.dtsi 的 vop_mmu 节点 iommu@fdd97e00，reg 两段各 0x100，一组管一条 AXI 总线）。
      // 它不是视频窗口：驱动按基址与长度认这一块，不依赖块序号；缺块或长度不足 0x200 时按固定地址 0xFDD97E00
      // 自映射。目前只读不写：接管与停机交回各读一次两组寄存器与 VOP2 的 SYS_CTRL_AXI_LUT_CTRL_IMD 写日志行。
      // 固件 DSDT 里没有这一块。
      // 第 21、22 块是 RGA3 两个核的窗口：核 0 0xFDB60000/0x1000、核 1 0xFDB70000/0x1000，基址与长度取厂商设备树
      // rga3_core0/rga3_core1 的 reg。每块同时盖住该核的单元与它的 IOMMU（IOMMU 在块内 +0xF00，长 0x100），
      // 因此一核一块、不再单列 IOMMU 内存。固件 DSDT 里没有这两块。
      // 第 23 块是 IEP2 的窗口 0xFDBB0000/0x1000：盖住单元、性能计数 0x600～0x61C 与 +0x800 的 IOMMU（长 0x100），
      // 按基址识别并建一块映射，不访问寄存器（PD_VDPU 可能断电）；设备树的 reg 与 IOMMU 节点各只声明 0x500 与 0x100，
      // 本表给一块 0x1000 才能同时盖住两者。固件 DSDT 里没有这一块。
      // 驱动见到 7 块内存时六块窗口都用资源映射；见到 6 块时前五块用资源映射、Gamma 窗口按固定地址 0xFDD95000
      // 自映射；见到 8 块及以上时前 7 块照此判定，第 8 块起按基址识别视频窗口（vdec0 0xFDC38000/0x800、
      // AV1 解码器 0xFDC70000/0x800、AV1 的 VSI IOMMU 0xFDCA0000/0x600、venc0/venc1 的四块、vdec1 0xFDC48000/0x800、
      // VDPU121 0xFDB50000/0x1000、rkjpegd 0xFDB90000/0x500、VEPU121 0xFDBA0000/0x10000、
      // RGA3 的 0xFDB60000/0x1000 与 0xFDB70000/0x1000）；
      // 旧表只有第 1 块时全部自映射。
      // 窗口长度：VOP2 0xFDD90000/0x4200 与 HDMI0/HDMI1 0x20000、PHY1 0xFED70000/0x10000 同旧显示节点；
      // HDMI1 长度按 HDMI0 类推（推断），PHY0 基址 0xFED60000 按
      // [参考: ../edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h 的 HDMI0TX_PHY_BASE 与 HDMI1TX_PHY_BASE]。
      // VOP2 gamma-lut 0xFDD95000/0x1000 是 1024 项、每项 32 位的表；驱动装 Gamma 表要用它，
      // 所以它随显示资源并在 GPU0 节点里（旧显示节点的那一块已随节点一起删除）。
      // 中断顺序就是驱动认中断的顺序（共 31 路）：前三个 job、mmu、gpu（DT interrupt-names 同序），第 4 个 vop（VOP2），
      // 第 5、6 个是 vdec0 的解码核与其 IOMMU（DT 的 irq_rkvdec0 与 irq_rkvdec0_mmu），第 7、8 个是 AV1 解码器
      // （DT 的 irq_av1）与它的 VSI IOMMU（DT 的 irq_av1_iommu），第 9～14 个是编码核 0/1 与其两组 IOMMU
      // （venc0、venc0 的两组 IOMMU、venc1、venc1 的两组 IOMMU），第 15、16 个是 vdec1 的解码核与其 IOMMU
      // （DT 的 irq_rkvdec1 与 irq_rkvdec1_mmu，接在编码核之后），第 17、18 个是 VDPU121 的解码器（SPI 119）与
      // 它的 IOMMU（SPI 118），第 19、20 个是 rkjpegd（SPI 129）与它的 IOMMU（SPI 130），接在 vdec1 之后。
      // 第 21～28 个是 VEPU121 四个核的编码中断与各自的 IOMMU（核 0～3 依次 SPI 122/121、124/123、126/125、128/127），
      // 接在 rkjpegd 之后。第 29、30 个是 RGA3 两个核（SPI 114、115），接在 VEPU121 之后；每路同时是该核与它的
      // IOMMU 的中断，两份设备树的中断号都写在单元节点与 IOMMU 节点上，本表只登记一路。第 31 个是 IEP2 与它的
      // IOMMU（SPI 117，共用一路），接在 RGA3 之后。
      // 前三个进 Irq[]；第 4 个（VOP2）与第 5～31 个只登记资源信息，其中第 5～31 的二十七路是视频单元的中断，
      // 见 docs/video/platform/interrupts/design.md。
      // GSIV = SPI + 32。
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0xFB000000, 0x00200000)   // GPU 寄存器
        Memory32Fixed (ReadWrite, 0xFDD90000, 0x00004200)   // VOP2 主寄存器
        Memory32Fixed (ReadWrite, 0xFDE80000, 0x00020000)   // HDMI0（DW HDMI QP）
        Memory32Fixed (ReadWrite, 0xFDEA0000, 0x00020000)   // HDMI1（DW HDMI QP）
        Memory32Fixed (ReadWrite, 0xFED60000, 0x00010000)   // HDPTX PHY0
        Memory32Fixed (ReadWrite, 0xFED70000, 0x00010000)   // HDPTX PHY1
        Memory32Fixed (ReadWrite, 0xFDD95000, 0x00001000)   // VOP2 Gamma 查找表（1024 项）
        Memory32Fixed (ReadWrite, 0xFDC38000, 0x00000800)   // vdec0：link、function、cache 段与两组 IOMMU
        Memory32Fixed (ReadWrite, 0xFDC70000, 0x00000800)   // AV1 解码器（VDPU981）
        Memory32Fixed (ReadWrite, 0xFDCA0000, 0x00000600)   // AV1 的 VSI IOMMU
        Memory32Fixed (ReadWrite, 0xFDBD0000, 0x00006000)   // venc0 编码核（VEPU580）
        Memory32Fixed (ReadWrite, 0xFDBDF000, 0x00000080)   // venc0 的 IOMMU 组（+0x00、+0x40）
        Memory32Fixed (ReadWrite, 0xFDBE0000, 0x00006000)   // venc1 编码核（VEPU580）
        Memory32Fixed (ReadWrite, 0xFDBEF000, 0x00000080)   // venc1 的 IOMMU 组（+0x00、+0x40）
        Memory32Fixed (ReadWrite, 0xFDC48000, 0x00000800)   // vdec1：link、function 段与两组 IOMMU
        Memory32Fixed (ReadWrite, 0xFDB50000, 0x00001000)   // VDPU121：VEPU2 段、解码段 +0x400、IOMMU +0x800
        Memory32Fixed (ReadWrite, 0xFDB90000, 0x00000500)   // rkjpegd：寄存器与 IOMMU +0x480
        Memory32Fixed (ReadWrite, 0xFDBA0000, 0x00010000)   // VEPU121：四个编码核、IOMMU +0x800、清缓存 +0xC10
        Memory32Fixed (ReadWrite, 0xFDE50000, 0x00004000)   // DP0（USB-C 口的 DisplayPort 输出控制器）
        Memory32Fixed (ReadWrite, 0xFDD97E00, 0x00000200)   // vop_mmu（VOP2 的 IOMMU）：两组寄存器 +0x000、+0x100
        Memory32Fixed (ReadWrite, 0xFDB60000, 0x00001000)   // RGA3 核 0：单元与 IOMMU +0xF00
        Memory32Fixed (ReadWrite, 0xFDB70000, 0x00001000)   // RGA3 核 1：单元与 IOMMU +0xF00
        Memory32Fixed (ReadWrite, 0xFDBB0000, 0x00001000)   // IEP2：单元、性能计数与 IOMMU +0x800
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 124 }   // job = SPI 92
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 125 }   // mmu = SPI 93
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 126 }   // gpu = SPI 94
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 188 }   // vop = SPI 156（VOP2）
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 127 }   // vdec0 解码核 = SPI 95
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 128 }   // vdec0 的 IOMMU = SPI 96
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 140 }   // AV1 解码器 = SPI 108
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 141 }   // AV1 的 VSI IOMMU = SPI 109
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 133 }   // venc0 编码核 = SPI 101
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 131 }   // venc0 的 IOMMU 组 0 = SPI 99
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 132 }   // venc0 的 IOMMU 组 1 = SPI 100
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 136 }   // venc1 编码核 = SPI 104
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 134 }   // venc1 的 IOMMU 组 0 = SPI 102
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 135 }   // venc1 的 IOMMU 组 1 = SPI 103
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 129 }   // vdec1 解码核 = SPI 97
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 130 }   // vdec1 的 IOMMU = SPI 98
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 151 }   // VDPU121 解码器 = SPI 119
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 150 }   // VDPU121 的 IOMMU = SPI 118
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 161 }   // rkjpegd = SPI 129
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 162 }   // rkjpegd 的 IOMMU = SPI 130
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 154 }   // VEPU121 核 0 = SPI 122
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 153 }   // VEPU121 核 0 的 IOMMU = SPI 121
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 156 }   // VEPU121 核 1 = SPI 124
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 155 }   // VEPU121 核 1 的 IOMMU = SPI 123
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 158 }   // VEPU121 核 2 = SPI 126
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 157 }   // VEPU121 核 2 的 IOMMU = SPI 125
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 160 }   // VEPU121 核 3 = SPI 128
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 159 }   // VEPU121 核 3 的 IOMMU = SPI 127
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 146 }   // RGA3 核 0 与它的 IOMMU = SPI 114
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 147 }   // RGA3 核 1 与它的 IOMMU = SPI 115
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 149 }   // IEP2 与它的 IOMMU = SPI 117（共用一路）
      })

      // PMU1（TF-A 叫 PMU2，PMU0_BASE 0xFD8D0000 + 0x8000），常开域，任何时候读写都安全
      OperationRegion (PMUR, SystemMemory, 0xFD8D8000, 0x300)
      Field (PMUR, DWordAcc, NoLock, WriteAsZeros) {
        Offset (0x10C), BISC, 32,       // BUS_IDLE_SFTCON0  bit0 GPU 总线空闲请求，写时 bit16 为写使能
        Offset (0x118), BIAK, 32,       // BUS_IDLE_ACK0     bit0 空闲应答
        Offset (0x120), BIST, 32,       // BUS_IDLE_ST0      bit0 1 = 已空闲
        Offset (0x14C), PGSC, 32,       // PWR_GATE_SFTCON0  bit0 1 = 关、0 = 开，写时 bit16 为写使能
        Offset (0x180), PGST, 32,       // PWR_GATE_ST0      bit0 1 = 关（只记录，不作判据）
        Offset (0x290), RPST, 32        // BISR_STATUS4      bit1 1 = 上电且修复完成（Linux 用这个判上电）
      }

      // CRU，常开域。高 16 位是低 16 位的逐位写使能：每次整 32 位直写，没有读改写。
      OperationRegion (CRUR, SystemMemory, 0xFD7C0000, 0x910)
      Field (CRUR, DWordAcc, NoLock, WriteAsZeros) {
        Offset (0x578), S158, 32,       // CLKSEL_CON158  [4:0] 分频  [7:5] 源（0 = GPLL）  bit14 1 = PVTPLL 路径
        Offset (0x908), G066, 32,       // GATE_CON66（1 = 门关）bit1 clk_gpu_src  bit4 clk_gpu  bit6 coregroup  bit7 stacks
        Offset (0x90C), G067, 32        // GATE_CON67（只留作诊断，方法里不写）
      }

      // 1 = PD_GPU 已上电
      Method (PWST, 0, Serialized) {
        Return ((RPST >> 1) & 1)
      }

      // 开门控：clk_gpu_src(bit1) clk_gpu(bit4) coregroup(bit6) stacks(bit7)，同 Linux 管的四个。
      // 返回 GATE_CON66 里 bit1/3/4/6/7/8..14 的门关位，0 = 全开。
      Method (CLKE, 0, Serialized) {
        G066 = 0x00D20000
        Return (G066 & 0x7FDA)
      }

      // 关同样四个门。返回 0xD2 = 四个都关了。
      Method (CLKD, 0, Serialized) {
        G066 = 0x00D200D2
        Return (G066 & 0xD2)
      }

      // clk_gpu_src = GPLL(1188 MHz) / (Arg0 + 1)，普通 PLL 路径；三次写的顺序同 BL31 clk_gpu_set_rate。
      // Arg0 = 5 -> 198 MHz。返回 CLKSEL_CON158 & 0x40FF（期望 = Arg0）。
      Method (CKDV, 1, Serialized) {
        S158 = 0x001F0000 | (Arg0 & 0x1F)
        S158 = 0x00E00000
        S158 = 0x40000000
        Return (S158 & 0x40FF)
      }

      // 上电 + 撤销总线空闲。前提：vdd_gpu_s0 有电（edk2 开机已开 750 mV）、CKDV/CLKE 已做。
      // 返回 0 成功；1 上电超时；2 ack 超时；3 idle 超时（各 1000 × Stall(10) = 10 ms 忙等）。
      Method (PWON, 0, Serialized) {
        If (((RPST >> 1) & 1) == 0) {
          PGSC = 0x00010000
          Local0 = 0
          While (((RPST >> 1) & 1) == 0) {
            If (Local0 >= 1000) {
              Return (1)
            }
            Stall (10)
            Local0++
          }
        }
        BISC = 0x00010000
        Local0 = 0
        While ((BIAK & 1) != 0) {
          If (Local0 >= 1000) {
            Return (2)
          }
          Stall (10)
          Local0++
        }
        Local0 = 0
        While ((BIST & 1) != 0) {
          If (Local0 >= 1000) {
            Return (3)
          }
          Stall (10)
          Local0++
        }
        Return (0)
      }

      // 请求总线空闲 + 下电。前提：GPU 已停（MCU 停、无在途访存）、时钟仍开（NIU 握手要时钟）。
      // 返回 0 成功；1 下电超时；2 ack 超时；3 idle 超时。
      Method (PWOF, 0, Serialized) {
        BISC = 0x00010001
        Local0 = 0
        While ((BIAK & 1) == 0) {
          If (Local0 >= 1000) {
            Return (2)
          }
          Stall (10)
          Local0++
        }
        Local0 = 0
        While ((BIST & 1) == 0) {
          If (Local0 >= 1000) {
            Return (3)
          }
          Stall (10)
          Local0++
        }
        PGSC = 0x00010001
        Local0 = 0
        While (((RPST >> 1) & 1) != 0) {
          If (Local0 >= 1000) {
            Return (1)
          }
          Stall (10)
          Local0++
        }
        Return (0)
      }
    }

    // HRX0：HDMI 接收控制器（HDMI 输入采集），采集驱动 rk3588hdmirx.sys 绑定 ACPI\RKCP3008；
    // 节点内容对应 docs/hdmi-rx/capture/controller/design.md 的"HRX-CAP-CTRL-ACPI ACPI 节点"一节。
    // _CCA 0：接收控制器的 DMA 不经缓存一致的互连（设备树没有 dma-coherent）。_STA 显式返回 0xF（存在且启用）。
    // 不声明 hdmi/cec 中断：hdmi 中断在开发板固件下由 BL31 处理，Windows 收不到，采集驱动用轮询；CEC 不实施。
    // 也不写 _DEP 与 External：GpioInt 的资源源是字符串，不需要引用固件的对象。
    // 资源顺序就是驱动认资源的顺序：第 1 块内存 = 接收控制器寄存器，第 1 个中断 = dma（帧 DMA），
    // 第 2 个中断 = 5V 检测的 GPIO 中断（\_SB.GPI2 第 15 脚 GPIO2_B7，双沿）。
    Device (HRX0) {
      Name (_HID, "RKCP3008")
      Name (_UID, 0)
      Name (_CCA, 0)
      Method (_STA) { Return (0xF) }
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0xFDEE0000, 0x00006000)   // 接收控制器寄存器
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 211 }   // dma = SPI 179
        GpioInt (Edge, ActiveBoth, Exclusive, PullNone, 0, "\\_SB.GPI2") { 15 }   // 5V 检测，双沿
      })
    }

    // 连接器节点，给连接器驱动 rk3588usbc.sys（UcmTcpciCx 的客户端）用：本节点是端口控制器，
    // 子设备 CON0 是连接器。资源顺序就是驱动认资源的顺序：1 个 I2C 连接（FUSB302，0x22，\_SB.I2C4）、
    // 1 个 GPIO 中断（INT_N，GPIO3_B4 = 12）、2 个 GPIO 输出连接（5V 开关 GPIO2_B6 = 14；
    // SBU 偏置 GPIO0_C4/C5 = 20/21）、1 块内存（组合 PHY0 的 PCS 与 PMA，0xFED80000）。GRF 与 CRU
    // 是几个驱动共用的块，不写进资源。控制器只在资源里以字符串出现，因此不需要 External；也不写 _DEP。
    Device (USBC) {
      Name (_HID, "RKCP3007")
      Name (_UID, 0)
      Name (_CRS, ResourceTemplate () {
        I2cSerialBusV2 (0x22, ControllerInitiated, 400000, AddressingMode7Bit, "\\_SB.I2C4", 0, ResourceConsumer, , Exclusive)
        GpioInt (Level, ActiveLow, Exclusive, PullNone, 0, "\\_SB.GPI3", 0, ResourceConsumer) { 12 }
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly, "\\_SB.GPI2", 0, ResourceConsumer) { 14 }
        GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly, "\\_SB.GPI0", 0, ResourceConsumer) { 20, 21 }
        Memory32Fixed (ReadWrite, 0xFED80000, 0x00010000)
      })

      // 连接器子设备：没有 _HID，靠 _ADR 0 挂在端口控制器下，由 UcmTcpciCx 建连接器。
      Device (CON0) {
        Name (_ADR, 0)

        // _UPC：可连接；类型 0x09 = Type-C，USB2 与 SuperSpeed，带切换器。
        Name (_UPC, Package (0x04) { 0x01, 0x09, 0x00, 0x00 })

        // _PLD：照微软示例表的写法，20 字节缓冲（ACPI 的物理位置描述符版本 2 的长度）。
        // 组号与组内位置决定系统里的连接器 ID，本口的组号为 0、组内位置为 1。按 Windows 的
        // ACPI_PLD_BUFFER 字段布局，组号占第 9 字节 bit7 与第 10 字节 bit6:0，组内位置占
        // 第 10 字节 bit7 与第 11 字节 bit6:0；因此第 10、11 字节为 0x80、0x00。
        Name (_PLD, Package (0x01) {
          Buffer (0x14) {
            0x82,                    // 版本 2，忽略颜色
            0x00, 0x00, 0x00,        // 颜色
            0x00, 0x00, 0x00, 0x00,  // 宽、高
            0x69,                    // 用户可见；后面板；垂直位置居中
            0x0C,                    // 水平位置 0；形状 = 竖直矩形；组方向 0
            0x80, 0x00,              // 组号 0、组内位置 1
            0x00, 0x00, 0x00, 0x00,  // 不可弹出
            0xFF, 0xFF, 0xFF, 0xFF   // 垂直、水平偏移未提供
          }
        })

        // _DSD：连接器能力表，八项依次为工作方式、供电电流、音频附件、PD、电源角色、
        // 供电 PDO、受电 PDO、交替模式。能力 ID 与取值的含义见 connector/design.md 的"ACPI 节点"一节。
        // 第一个元素是能力表的 UUID 6b856e62-40f4-4688-bd46-5e888a2260de。写成 16 字节缓冲而不用
        // ToUUID()：iasl 不认这个 UUID，会出一条 Remark，而本表的编译把 Remark 也当失败。
        Name (_DSD, Package (0x02) {
          Buffer (0x10) {
            0x62, 0x6E, 0x85, 0x6B,  // UUID 第一组 6b856e62，小端
            0xF4, 0x40,              // 第二组 40f4
            0x88, 0x46,              // 第三组 4688
            0xBD, 0x46,              // 第四组 bd46
            0x5E, 0x88, 0x8A, 0x22, 0x60, 0xDE   // 第五组 5e888a2260de
          },
          Package (0x08) {
            Package (0x02) { 1, 4 },                                       // 工作方式：DRP
            Package (0x02) { 2, 4 },                                       // 供电电流：3.0 A
            Package (0x02) { 3, 0 },                                       // 无音频附件
            Package (0x02) { 4, 1 },                                       // 支持 PD
            Package (0x02) { 5, 3 },                                       // 电源角色：受电与供电
            Package (0x02) { 6, Package (0x01) { 0x0401912C } },           // 供电 PDO：包内一个元素，固定 5 V、3 A、USB 通信
            Package (0x02) { 7, Package (0x01) { 0x04019064 } },           // 受电 PDO：包内一个元素，固定 5 V、1 A、USB 通信
            Package (0x02) { 8, Package (0x02) { 0xFF01, 0x00001C46 } }    // 交替模式：SVID 0xFF01、DP 模式
          }
        })
      }
    }

    // M.2 B 键槽（LTE 模块）的三根控制线。三根线都从 SoC 直接接到插槽，中间没有反相：
    //   power     GPIO2_B1 -> 插槽脚 6  FULL_CARD_POWER_OFF#  高：模块开机      低：模块关机
    //   airplane  GPIO3_A6 -> 插槽脚 8  W_DISABLE1#           高：允许射频      低：关闭射频
    //   reset     GPIO2_B3 -> 插槽脚 67 RESET#                高：解除复位      低：模块保持复位
    // 固件与 Windows 都不驱动这三根线。复位线停在 SoC 缺省的下拉时，模块反复复位，USB 上约每 14 秒
    // 出现一次、1～2 秒后断开（开发板实测）。因此，_INI 在开机时按 power、airplane、reset 的次序把三根线
    // 设为输出高，相邻两根之间等 500 毫秒，模块在开机与射频信号稳定之后才离开复位。
    //
    // _HID 用 PNP0C02（主板资源）：Windows 自带的 machine.inf 以空驱动接管它，设备管理器里不出现
    // 没有驱动的设备；节点没有 _CRS，不占资源。_UID 9：固件里 _HID 或 _CID 为 PNP0C02 的设备用 0～4
    // （\_SB.SCMI 与 PCIe 各段的保留资源设备）。节点名不用 WWAN：固件以后定义同名节点时，整张表加载失败。
    //
    // 写法：GPIO 控制器的 SWPORT_DR_L（输出值）与 SWPORT_DDR_L（方向，1 = 输出）的高 16 位是低 16 位的
    // 逐位写掩码，掩码为 0 的位保持原值。每笔写入的掩码只含本线的一位，一次 32 位写入完成一根线的一项设置，
    // 不读寄存器，同组的其它脚（GPIO2_B6 是 Type-C 的 VBUS 使能，GPIO2_C0 是插槽与无线网卡的 3.3 V 使能）
    // 不变。每根线先写输出值、再改方向：方向切换的一刻脚上已是高电平，不出现低脉冲。
    // 两个 GPIO 控制器的 APB 时钟门（CRU GATE_CON17 bit0 = PCLK_GPIO2、bit2 = PCLK_GPIO3，1 = 门关）
    // 有一个关着时一笔都不写：门关时访问控制器的寄存器可能使总线停止响应（推断）。
    // 关机与重启时不把线放回：重启时 SoC 复位把三根脚恢复为输入，复位线回到下拉，模块随之进入复位；
    // 依据与取舍见 docs/install/acpi/wwan-slot/design.md。
    Device (WWS0) {
      Name (_HID, "PNP0C02")
      Name (_UID, 9)

      OperationRegion (G2PT, SystemMemory, 0xFEC30000, 0x0C)
      Field (G2PT, DWordAcc, NoLock, WriteAsZeros) {
        G2DR, 32,                       // GPIO2 SWPORT_DR_L   B1 = bit9、B3 = bit11
        Offset (0x08), G2DD, 32         // GPIO2 SWPORT_DDR_L
      }
      OperationRegion (G3PT, SystemMemory, 0xFEC40000, 0x0C)
      Field (G3PT, DWordAcc, NoLock, WriteAsZeros) {
        G3DR, 32,                       // GPIO3 SWPORT_DR_L   A6 = bit6
        Offset (0x08), G3DD, 32         // GPIO3 SWPORT_DDR_L
      }
      // CRU 是常开域，任何时候读都安全；本节点只读这一个寄存器。
      OperationRegion (WCRU, SystemMemory, 0xFD7C0844, 0x04)
      Field (WCRU, DWordAcc, NoLock, WriteAsZeros) {
        G017, 32                        // GATE_CON17  bit0 PCLK_GPIO2、bit2 PCLK_GPIO3（1 = 门关）
      }

      // 六笔写入的值 = (1 << (16 + 位号)) | (1 << 位号)。
      Method (_INI, 0, Serialized) {
        If ((G017 & 0x05) == 0) {
          G2DR = 0x02000200               // power：GPIO2_B1 输出值 1
          G2DD = 0x02000200               // power：GPIO2_B1 设为输出
          Sleep (500)
          G3DR = 0x00400040               // airplane：GPIO3_A6 输出值 1
          G3DD = 0x00400040               // airplane：GPIO3_A6 设为输出
          Sleep (500)
          G2DR = 0x08000800               // reset：GPIO2_B3 输出值 1
          G2DD = 0x08000800               // reset：GPIO2_B3 设为输出
        }
      }
    }
#ifdef RKG_SSDT_AUDIO
    // 音频输出的三个 I2S 控制器节点，只出现在 `-D RKG_SSDT_AUDIO` 编出的表里：I2H0 与 I2H1 接两个 HDMI 口，
    // I2D0 接 USB-C 口的 DP0。社区的 rk3xi2sbus 绑定 RKCP3003，并为每个节点枚举一个 CSAUDIO 子设备，
    // csaudiork3x 驱动那个子设备。
    // 节点名不用 I2S4、I2S5、I2S6：固件以后也定义这些名字时重名会让整张表加载失败，GPU 设备随之消失。
    // _STA 用 CondRefOf 探测固件节点，存在时本节点返回 0 隐藏，以后不必改表。
    // 资源与 _INI 取值的来历见 docs/install/acpi/README.md 的"HDMI 音频的两个 I2S 节点"与"DP 音频的 I2S 节点"
    // 两节。
    Device (I2H0) {
      Name (_HID, "RKCP3003")
      Name (_UID, 5)
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0xFDDF0000, 0x00001000)                  // I2S5_8CH 寄存器
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 217 }  // SPI 185
      })
      Name (_DSD, Package () {
        ToUUID("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "rockchip,dma", "DMA2" },
          Package (2) { "rockchip,tx", 2 },
          Package (2) { "rockchip,tplg", "hdmi" },
          Package (2) { "rockchip,hdmi-port", 0 },
        }
      })
      Method (_DEP, 0, NotSerialized) {
        If (CondRefOf (\_SB.DMA2)) {
          Return (Package () { \_SB.DMA2 })
        }
        Local0 = Zero
        Return (Package (Local0) {})
      }

      // MCLK = 12.288 MHz：AUPLL 786.432 MHz（固件设置）经源分频值 0（不分频）、小数分频 1/64、
      // MCLK 选小数分频得到。CLKSEL_CON140 与 CLKSEL_CON142 按高 16 位写使能掩码写：同一个寄存器里还有
      // 别的时钟的选择器，bit0 是 HDMI 接收的音频时钟、[2:1] 与 [4:3] 是 EDP0 与 EDP1 的 200 MHz 时钟，
      // 掩码 0x07E0 与 0x0003 只覆盖 I2S5 自己的位，不动它们。CLKSEL_CON141 是整字的小数分频寄存器
      // （分子 [31:16]、分母 [15:0]），没有写使能掩码。CRU 是常开域，_INI 只在设备启动时写这三个寄存器。
      OperationRegion (I5C0, SystemMemory, 0xFD7C0530, 0x0C)
      Field (I5C0, DWordAcc, NoLock, Preserve) {
        S140, 32,                       // CLKSEL_CON140  [10] 源（1 = AUPLL）  [9:5] 源分频值
        S141, 32,                       // CLKSEL_CON141  小数分频的分子与分母
        S142, 32                        // CLKSEL_CON142  [1:0] MCLK 选择（1 = 小数分频）
      }

      Method (_INI, 0, Serialized) {
        S140 = 0x07E00400                 // 源选 AUPLL（bit10 = 1），源分频值 0
        S141 = 0x00010040                 // 分子 1、分母 64
        S142 = 0x00030001                 // MCLK 选小数分频（[1:0] = 1）
      }

      Method (_STA, 0, Serialized) {
        If (CondRefOf (\_SB.I2S5)) {
          Return (0)
        }
        Return (0x0F)
      }
    }

    Device (I2H1) {
      Name (_HID, "RKCP3003")
      Name (_UID, 6)
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0xFDDF4000, 0x00001000)                  // I2S6_8CH 寄存器
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 218 }  // SPI 186
      })
      Name (_DSD, Package () {
        ToUUID("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "rockchip,dma", "DMA2" },
          Package (2) { "rockchip,tx", 4 },
          Package (2) { "rockchip,tplg", "hdmi" },
          Package (2) { "rockchip,hdmi-port", 1 },
        }
      })
      Method (_DEP, 0, NotSerialized) {
        If (CondRefOf (\_SB.DMA2)) {
          Return (Package () { \_SB.DMA2 })
        }
        Local0 = Zero
        Return (Package (Local0) {})
      }

      // 与 I2H0 同一个 MCLK：AUPLL 不分频、小数分频 1/64、MCLK 选小数分频。掩码 0x01F8 只覆盖
      // CLKSEL_CON144 的 [8:3]，掩码 0x0003 只覆盖 CLKSEL_CON146 的 [1:0]；CLKSEL_CON146 的 bit7 与
      // [6:2] 属于 I2S6_8CH_RX 的源与分频，本项目的音频只用发送方向，保持固件留下的值。
      OperationRegion (I6C0, SystemMemory, 0xFD7C0540, 0x0C)
      Field (I6C0, DWordAcc, NoLock, Preserve) {
        S144, 32,                       // CLKSEL_CON144  [8] 源（1 = AUPLL）  [7:3] 源分频值
        S145, 32,                       // CLKSEL_CON145  小数分频的分子与分母
        S146, 32                        // CLKSEL_CON146  [1:0] MCLK 选择（1 = 小数分频）
      }

      Method (_INI, 0, Serialized) {
        S144 = 0x01F80100                 // 源选 AUPLL（bit8 = 1），源分频值 0
        S145 = 0x00010040                 // 分子 1、分母 64
        S146 = 0x00030001                 // MCLK 选小数分频（[1:0] = 1）
      }

      Method (_STA, 0, Serialized) {
        If (CondRefOf (\_SB.I2S6)) {
          Return (0)
        }
        Return (0x0F)
      }
    }

    // I2D0：DP0 的音频输入 SPDIF_TX2（0xFDDB0000），供社区的 rk3xi2sbus 与补丁版 csaudiork3x 输出 USB-C 口的 DP 声音。
    // 它在 PD_VO0 里，与 DP0 同一个电源域；DP 控制器的音频输入选 SPDIF（AUD_CONFIG1 的 AUDIO_INF_SELECT = 1）。
    // 原因：DPTX 的 I2S 口要求 512×fs 与 IEC 60958 控制位（TRM 第 9.3.6.1 节），而 SPDIF_TX2 硬件直接收 16 位立体声 PCM 并
    // 生成 512×fs BMC/IEC 60958 流（与官方 Linux BSP 相同），且走 DMA1 请求号 6，不与 HRXA（DMA2）冲突。
    // 资源与 _INI 取值的来历见 docs/install/acpi/README.md 的"DP 音频的 SPDIF 节点"一节。
    Device (I2D0) {
      Name (_HID, "RKCP3003")
      Name (_UID, 4)
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0xFDDB0000, 0x00001000)                  // SPDIF_TX2 寄存器
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 227 }  // SPI 195
      })
      // tplg 写 "hdmi"：csaudiork3x 只按 "hdmi" 建 HDMI 类播放端点（源码 Main/adapter.cpp 的
      // 拓扑名比较），hw.h 的 "dp" 常量没有使用者，写 "dp" 会得到扬声器端点。hdmi-port 2 是第三个口，
      // 补丁后的驱动按它报插孔状态与显示器信息，并按 ELD 的连接类型报 DisplayPort，同时按版本号自动识别 SPDIF_TX2。
      Name (_DSD, Package () {
        ToUUID("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "rockchip,dma", "DMA1" },
          Package (2) { "rockchip,tx", 6 },
          Package (2) { "rockchip,tplg", "hdmi" },
          Package (2) { "rockchip,hdmi-port", 2 },
        }
      })
      Method (_DEP, 0, NotSerialized) {
        If (CondRefOf (\_SB.DMA1)) {
          Return (Package () { \_SB.DMA1 })
        }
        Local0 = Zero
        Return (Package (Local0) {})
      }

      // MCLK_SPDIF2_DP0 = 24.576 MHz（512 × 48 kHz）：AUPLL 786.432 MHz（固件设置）经源分频值 0（不分频）、
      // 小数分频 2/64、MCLK 选小数分频得到。SPDIF_TX2 内部分频 MCD = 3（÷4）到 128 × fs，DPTX0 4 倍过采样。
      // 五个寄存器在 CRU 的三段不连续处，各开一个内存域；CRU 是常开域，_INI 只在设备启动时写这些寄存器。
      OperationRegion (S2C0, SystemMemory, 0xFD7C04E8, 0x0C)
      Field (S2C0, DWordAcc, NoLock, Preserve) {
        S122, 32,                       // CLKSEL_CON122  bit8 源（1 = AUPLL）  bit7:3 源分频值
        S123, 32,                       // CLKSEL_CON123  小数分频的分子与分母
        S124, 32                        // CLKSEL_CON124  [1:0] MCLK 选择（1 = 小数分频）
      }
      OperationRegion (S2GC, SystemMemory, 0xFD7C08E4, 0x04)
      Field (S2GC, DWordAcc, NoLock, Preserve) {
        G057, 32                        // GATE_CON57  bit2 HCLK、bit3 源、bit4 小数分频、bit5 MCLK（1 = 门关）
      }
      OperationRegion (S2RS, SystemMemory, 0xFD7C0AE4, 0x04)
      Field (S2RS, DWordAcc, NoLock, Preserve) {
        R057, 32                        // SOFTRST_CON57  bit2 H 域、bit6 M 域（1 = 复位）
      }

      Method (_INI, 0, Serialized) {
        // 掩码 0x01F8 只覆盖 CLKSEL_CON122 的 bit8（源选择）与 bit7:3（源分频）；同一寄存器的 [1:0] 属于
        // mclk_i2s8_8ch_tx_sel，不在掩码里，保持原值。
        S122 = 0x01F80100                 // 源选 AUPLL（bit8 = 1），源分频值 0
        S123 = 0x00020040                 // 分子 2、分母 64（786.432 MHz * 2 / 64 = 24.576 MHz）
        // 掩码 0x0003 只覆盖 CLKSEL_CON124 的 [1:0]（mclk_4x_spdif2_dp0 选择）；同一寄存器的 bit8 与 [7:3]
        // 属于 spdif5_dp1，不在掩码里。
        S124 = 0x00030001                 // MCLK 选小数分频（[1:0] = 1）
        // 掩码 0x003C0000 覆盖 GATE_CON57 的 bit2～5 四个门，写入 0 = 四个门开：hclk_spdif2_dp0(2)、
        // clk_spdif2_dp0_src(3)、clk_spdif2_dp0_frac(4)、mclk_spdif2_dp0(5)。同一寄存器的 bit0..1 属于
        // I2S8、bit6..10 属于 SPDIF5_DP1，都不在掩码里。
        G057 = 0x003C0000                 // 四个门打开（1 = 门关）
        // 掩码 0x00440000 覆盖 SOFTRST_CON57 的 bit2（SRST_H_SPDIF2_DP0）与 bit6（SRST_M_SPDIF2_DP0），
        // 写入 0 = 复位放开。同一寄存器的 bit1 属于 I2S8、bit7/11 属于 SPDIF5_DP1，都不在掩码里。
        R057 = 0x00440000                 // H 域与 M 域复位放开（1 = 复位）
      }

      // _STA 读 PMU1 的 BISR_STATUS4（+0x290）bit17 判 PD_VO0 是否上电。PMU1 是常开域，任何时候读都安全。
      OperationRegion (S2PM, SystemMemory, 0xFD8D8290, 0x04)
      Field (S2PM, DWordAcc, NoLock, Preserve) {
        PWR4, 32                        // BISR_STATUS4  bit17 1 = PD_VO0 已上电
      }

      Method (_STA, 0, Serialized) {
        If (CondRefOf (\_SB.SPD2)) {
          Return (0)
        }
        // SPDIF_TX2 在 PD_VO0 里：电源域关着时访问它的寄存器会使总线停止响应，因此域没上电时不启动驱动。
        If (((PWR4 >> 17) & 1) == 0) {
          Return (0)
        }
        Return (0x0F)
      }
    }

    // HRXA：HDMI 接收一侧的音频输入设备（I2S7_8CH），给本项目的输入音频驱动 rk3588hdmirxaud.sys 绑定
    // ACPI\RKCP3009；节点内容对应 docs/hdmi-rx/capture/audio/design.md 的"HRXA 节点"一节。与两个 I2H 节点
    // 不同，本节点没有 _INI：I2S7 是从设备，位时钟与帧时钟由接收控制器给出，I2S7 的时钟门控与复位由驱动
    // 在启动时判定 PD_VO1 已上电、HCLK_VO1 已开之后自己写（audio/design.md 的"输入音频驱动"）。
    // _CCA 0：I2S7 的 DMA 不经缓存一致的互连（设备树没有 dma-coherent）。_DEP 与两个 I2H 节点相同，是
    // 依赖 \_SB.DMA2 的方法：驱动的启动路径要打开 \DosDevices\DMA2 取 pl330dma 的接口，需要 pl330dma 先启动。
    // 硬件 ID 不用 RKCP3003：用它时社区的 rk3xi2sbus 会绑定本节点并枚举 csaudiork3x 的子设备，而
    // csaudiork3x 只有主模式与 48 kHz。节点名不用 I2S7：与两个 I2H 节点同理，固件以后定义同名节点时
    // 重名会让整张表加载失败，GPU 设备随之消失。
    Device (HRXA) {
      Name (_HID, "RKCP3009")
      Name (_UID, 0)
      Name (_CCA, 0)
      Method (_STA) { Return (0xF) }
      Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0xFDDF8000, 0x00001000)                  // I2S7_8CH 寄存器
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 219 }  // SPI 187
      })
      Name (_DSD, Package () {
        ToUUID("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "rockchip,dma", "DMA2" },
          Package (2) { "rockchip,rx", 21 },
        }
      })
      Method (_DEP, 0, NotSerialized) {
        If (CondRefOf (\_SB.DMA2)) {
          Return (Package () { \_SB.DMA2 })
        }
        Local0 = Zero
        Return (Package (Local0) {})
      }
    }
#endif
  }

  // GPU 温控区。_TZD 列出 \_SB.GPU0：Windows 向它查询散热接口，封装温度越过 _PSV 后经该接口给出
  // 性能百分比（0 为完全节流，100 为不节流），驱动换成频率上限。各对象的用途与依据：
  //   _DEP、_DSM：温度来自固件温控区 TZ00 同一个传感器设备 \_SB.TADC（rk3588tsadc，读封装中心
  //        TSADC 通道 0）。_DSM 功能 2 返回传感器设备的路径，_DEP 依赖它，写法同固件
  //        [参考: ../edk2-rk3588-pr/edk2-rk3588 的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Thermal.asl:136-149]。
  //        一个传感器可供多个温控区，温控区以 _DSM 功能 2 指定传感器并以 _DEP 依赖它
  //        [参考: ../ext-src/ms-learn/thermal-design-guide.html:1048、1056]。越过 _PSV 须由硬件事件通知
  //        [参考: ../ext-src/ms-learn/thermal-design-guide.html:1307]，开发板实测 Windows 不按 _TZP 轮询 _TMP；
  //        传感器驱动在温度越过阈值时完成读请求，就是这一通知。
  //        固件没有 \_SB.TADC 时：_DEP 返回空包，_DSM 功能 0 仅报告功能 0（0x01）、不报告功能 2，表正常加载；
  //        本区没有越限通知，不会要求降频，GPU 仍由驱动内部按 GPU 通道温度降频。
  //        \_SB.TADC 仅在 CondRefOf 成立的分支里引用，不存在时不解析该名称。
  //   _TMP：没有传感器驱动时 WMI 的读数，温控区也必须有温度方法。只读 TSADC DATA(0)（0xFEC0002C），
  //        码值换算表与整数除法同固件 TCVT [参考: 同上 Thermal.asl:28-42]，码值 0 时为 2332（-40 °C）。
  //        TSRG、PTMP 是本区自己的名字，不与固件 \_SB 下的 TSAD、TSD0、TCVT 重名（SSDT 与 DSDT 重复定义
  //        同一对象时，开发板曾停止响应）。OperationRegion 不是资源，不与 \_SB.TADC 的 _CRS 冲突；
  //        固件同样一边在 _CRS 列出这段寄存器、一边用 OperationRegion 读它。本表不写 TSADC。
  //   _PSV = 3582：85 °C，十分之一开尔文，85 × 10 + 2732 [参考: 同上 Thermal.asl:16]。
  //   _TC1 = 2、_TC2 = 3：Microsoft 设计指南的计算例 [参考: ../ext-src/ms-learn/thermal-design-guide.html:1319-1325]。
  //   _TSP = 10：取样间隔 1 s（单位 0.1 s，[参考: ../ext-src/ms-learn/thermal-design-guide.html:1193]），
  //        与传感器驱动的 1 s 轮询相同 [参考: ../rwd-pr/Rockchip-Windows-Drivers/drivers/thermal/rk3588tsadc/rk3588tsadc.c:30]。
  //   不设 _CRT（同一通道上固件 TZ00 已设 115 °C）、_HOT、_ACx、_TZP。
  // 测试变体（-D RKG_SSDT_TZ_TEST，仅由 tools/build-ssdt.ps1 -ThermalTest 编出，不进驱动包）：
  //   _PSV 改为方法，第一次求值时记下当时温度加 3 °C，用于在开发板上不升到 85 °C 就验证降频。
  Scope (\_TZ) {
    ThermalZone (TZG0) {
      Name (_TZD, Package () { \_SB.GPU0 })
      Method (_DEP, 0, NotSerialized) {
        If (CondRefOf (\_SB.TADC)) {
          Return (Package () { \_SB.TADC })
        }
        // 长度用变量给出（空包的写法见上文"来源与取舍"）。
        Local0 = Zero
        Return (Package (Local0) {})
      }
      Method (_DSM, 4, Serialized) {
        If (Arg0 == ToUUID ("14d399cd-7a27-4b18-8fb4-7cb7b9f4e500")) {
          If (Arg2 == 0) {
            If (CondRefOf (\_SB.TADC)) {
              Return (Buffer () { 0x05 })
            }
            Return (Buffer () { 0x01 })
          }
          If (Arg2 == 2) {
            If (CondRefOf (\_SB.TADC)) {
              Return ("\\_SB.TADC")
            }
          }
        }
        Return (Buffer () { 0 })
      }
      OperationRegion (TSRG, SystemMemory, 0xFEC00000, 0x30)
      Field (TSRG, DWordAcc, NoLock, Preserve) {
        Offset (0x2C),
        PTMP, 32
      }
      Method (_TMP, 0, Serialized) {
        Local0 = PTMP & 0x1FF
        If (Local0 <= 215) {
          Return (2332)
        }
        If (Local0 <= 285) {
          Return (2332 + (((Local0 - 215) * 650) / 70))
        }
        If (Local0 <= 350) {
          Return (2982 + (((Local0 - 285) * 600) / 65))
        }
        If (Local0 <= 395) {
          Return (3582 + (((Local0 - 350) * 400) / 45))
        }
        Return (3982)
      }
#ifdef RKG_SSDT_TZ_TEST
      // 测试触发点锁存第一次求值时的温度加 3 °C；后续求值不随负载温升改变。
      Name (PTRP, Zero)
      Method (_PSV, 0, Serialized) {
        If (PTRP == Zero) {
          PTRP = _TMP () + 30
        }
        Return (PTRP)
      }
#else
      Name (_PSV, 3582)
#endif
      Name (_TC1, 2)
      Name (_TC2, 3)
      Name (_TSP, 10)
    }
  }
}
