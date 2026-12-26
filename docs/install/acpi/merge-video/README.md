---
id: INS-ACPI-MVID
title: 视频资源并入 GPU 节点
paths:
  - driver/video_calc.h
  - driver/video_av1_calc.h
  - driver/video_venc_calc.h
  - driver/video.h
  - driver/device.c
  - driver/video_hw.c
  - driver/dispout_regs.h
  - driver/rk_res_desc.h
  - driver/rk_hw_map.h
---
# 视频资源并入 GPU 节点

GPU 设备节点的资源表给出视频单元的寄存器窗口与并入视频单元那一步的十路中断（vdec0 的两路、AV1 的两路、编码核 0/1 各一路与各自 IOMMU 组 0/1 的两路），驱动按基址识别窗口并建立映射。现行表共三十一路中断，其中视频二十七路，见 [GPU 设备节点的资源与判法](../gpu-node/reference.md#资源)。窗口的取值见 [GPU 设备节点的资源与方法](../gpu-node/reference.md) 的资源表；本文写测试 ACPI 表里的视频资源与中断、驱动的识别与登记规则、开发板验证步骤。

## 测试 ACPI 表里的资源

- 测试表 `acpi/gpu0-ssdt.asl` 的 `_CRS` 在 VOP2 Gamma 查找表之后放第 8 块内存：`Memory32Fixed (ReadWrite, 0xFDC38000, 0x00000800)`，就是 vdec0 的寄存器窗口。
- 窗口长 `0x800`，盖住四个段：link（`+0x000`，长 `0x100`）、function（`+0x100`）、cache（`+0x600`，长 `0x100`）与两组 IOMMU（`+0x700`、`+0x740`，各 `0x40`）。`tools/build-ssdt.ps1` 核对这第 8 块的基址与长度。
- AV1 的两块窗口（见[AV1 的两块窗口与两路中断](#av1-的两块窗口与两路中断)）在第 9、10 块：解码器 `0xFDC70000`/`0x800` 与它的 Verisilicon IOMMU `0xFDCA0000`/`0x600`。`tools/build-ssdt.ps1` 同样核对这两块。
- 没有第 8 块内存的表不触发视频识别，驱动行为与并入前相同；这些表见下一条规则。

## 驱动识别视频窗口的规则

- 资源表的前 7 块内存归显示窗口：GPU 寄存器、VOP2、两个 HDMI、两个 PHY、Gamma。内存块多于 7 块时，前 7 块按现有规则判定（`driver/dispout_regs.h` 的 `RkgDispCalcWinFromRes`），第 8 块起不再判为不合格。
- 第 8 块内存起按基址查已知视频窗口表（`driver/video_calc.h` 的 `RkgVidCalcWinFromRes`）。表中有 vdec0：基址 `0xFDC38000`，资源长度不小于 `0x800`；AV1 的两块基址也登记在这张表里，vdec0 的识别把它们视为已知、交 AV1 的识别处理（见[AV1 的两块窗口与两路中断](#av1-的两块窗口与两路中断)）。vdec0 窗口内是 link（`+0x000`，长 `0x100`）、function（`+0x100`）、cache（`+0x600`，长 `0x100`）三个段与两组 IOMMU（`+0x700`、`+0x740`，各 `0x40`）。
- 基址与长度都满足时识别成立：驱动用 `MmMapIoSpaceEx` 建立映射，只建映射、不访问寄存器。视频单元的电源域可能断电，电源域断电时读写寄存器会阻塞总线；寄存器访问只发生在按需探测里，探测先做"能否访问"的判定。
- 基址不在表里的内存块按未知窗口忽略，写一行 `W` 日志：`video: memory resource <n> at <pa>/<len> is not a known video window; ignored`。基址对上但长度不足的块按同一规则忽略，行里的 `<len>` 可见实际长度。同一原因仅写第一块。
- 同一基址出现多块时取第一个长度足够的，其余忽略（长度不足的块仍按上一条规则写 `W` 日志）。
- 映射失败时只写一行 `W` 日志，GPU 设备仍然正常启动。
- 识别成功时写 `I` 日志：`video: window vdec0 <pa>/<len> from the ACPI resource list`。
- 拆除设备时，vdec0 窗口的映射与 GPU 寄存器窗口一起解除（`driver/video_hw.c` 的 `RkgVidUnmapAll`，由 `driver/device.c` 的拆除路径调）。
- 没有第 8 块内存（一块的旧表与未加视频窗口的七块表）时，驱动不做视频识别，行为与并入前相同。

## 中断

- `_CRS` 在前四路中断（job 124、mmu 125、gpu 126、vop 188）之后给十路视频中断：GSIV 127（vdec0 的解码核，SPI 95）、GSIV 128（vdec0 的 IOMMU，SPI 96）、GSIV 140（AV1 解码器，SPI 108）、GSIV 141（AV1 的 IOMMU，SPI 109）、GSIV 133（编码核 0，SPI 101）、GSIV 131（编码核 0 的 IOMMU 组 0，SPI 99）、GSIV 132（编码核 0 的 IOMMU 组 1，SPI 100）、GSIV 136（编码核 1，SPI 104）、GSIV 134（编码核 1 的 IOMMU 组 0，SPI 102）与 GSIV 135（编码核 1 的 IOMMU 组 1，SPI 103）。写法与前四路相同（`Level`、`ActiveHigh`、`Exclusive`），`tools/build-ssdt.ps1` 逐路核对 GSIV 与属性。
- 前三个进驱动的 `Irq[]`；vop 与这十路只登记资源信息，不进 `Irq[]`（`driver/device.c` 的 `GpuParseResources`）。原因：`Irq[]` 的三项带 GPU 的屏蔽镜像与计数，视频的屏蔽在 vdec0 的 function 段、两组 IOMMU 的 `INT_MASK` 与编码核自己的寄存器里。
- 视频的寄存器地址不随中断号来：vdec0 用窗口基址，两组 IOMMU 用窗口的 `+0x700` 与 `+0x740`，AV1 的两路用 AV1 的两块窗口，编码核 0/1 用各自窗口基址，它们的 IOMMU 组 0/1 在各自 IOMMU 组窗口的 `+0x00` 与 `+0x40`。资源表只提供"有这几路中断"这一事实。
- 驱动按 `I` 级写视频中断的登记（`driver/video_hw.c` 的 `RkgVidIrqResReport`）：先写一行路数 `video: interrupt resources: <n> video interrupt(s) of <m> interrupt resource(s); one line per unit follows`，再按单元各写一行，例如 `video: interrupt resources: venc0 (index …): venc0 gsiv 133 (translated vector …, level), venc0 iommu0 gsiv 131 (translated vector …, level), venc0 iommu1 gsiv 132 (translated vector …, level)`。十路都给出时单元行依次是 `vdec0`、`av1`、`venc0`、`venc1`，`index` 后是该单元各路在视频中断登记数组里的首尾索引，依次为 0 至 1、2 至 3、4 至 6、7 至 9。按单元分行是因为全部各路写在一行（十二路时约 650 字符）会超过日志的单行上限 512 字节而被截断。行内的向量是系统给的翻译后向量，与 GSIV 不同时以这些行为准。
- 只给出 vdec0 一对（旧表）时只写路数行与 `vdec0` 一行；只给出 vdec0 与 AV1 的四路时写路数行与 `vdec0`、`av1` 两行。十二路的表再写 `vdec1` 一行，十六路的表再写 `vdpu121`、`jpegd` 各一行（见[中断分派的设计](../../../video/platform/interrupts/design.md)的"资源登记"一节）。没有视频中断的表不写登记行，设备正常启动；路数不是 2、4、10、12、16 的表写一行 `W`，写明收到的路数与最后一路的 GSIV。
- ISR 读哪些寄存器、认领哪一路、上电与下电时屏蔽与标志的先后，见[中断分派的设计](../../../video/platform/interrupts/design.md)。ISR 接入之前这些路不会被认领；视频单元没有上电时这些路也不会有中断。

## AV1 的两块窗口与两路中断

AV1 解码单元（VDPU981）与它的 Verisilicon IOMMU 各占一块寄存器窗口、一路中断，与 vdec0 的做法相同：基址与长度登记在已知视频窗口表里，识别之后只建映射、不访问寄存器；中断只登记资源信息。AV1 单元尚未上过电，寄存器的访问规则与后续接入见 AV1 平台各文档（`docs/video/platform/`）。

- 测试表的 `_CRS` 在 vdec0 窗口之后放第 9 块内存：`Memory32Fixed (ReadWrite, 0xFDC70000, 0x00000800)`，是 AV1 解码器的寄存器窗口；第 10 块：`Memory32Fixed (ReadWrite, 0xFDCA0000, 0x00000600)`，是它的 Verisilicon IOMMU 的寄存器窗口。基址与长度取设备树的 av1d 与 av1-iommu 节点 [参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1464-1486]。
- 两块窗口由 `driver/video_av1_calc.h` 的 `RkgVidAv1CalcWinFromRes` 识别（`driver/video_calc.h` 的已知窗口表登记两个基址，vdec0 的识别不把它们报为未知）。识别与忽略规则和 vdec0 相同：长度不足的块不识别、写一行 `W`（文案与 vdec0 的相同，实际长度在行里可见）；同一基址出现多块时取第一块长度足够的；基址不在已知窗口表里的块由 vdec0 的识别按未知块报出，这里不重复报。
- 识别成立时按 vdec0 的写法映射（`MmMapIoSpaceEx`，NOCACHE，`driver/video_hw.c` 的 `RkgVidWinMapFromRes`），各自写一行 `I` 日志：`video: window av1 <pa>/<len> from the ACPI resource list` 与 `video: window av1 iommu <pa>/<len> from the ACPI resource list`。映射失败只写一行 `W`，设备仍然正常启动。拆除设备时，两块映射与 GPU 寄存器窗口、vdec0 窗口一起解除（`driver/video_hw.c` 的 `RkgVidUnmapAll`）。
- 两路中断是 `_CRS` 里第 3、4 路视频中断（GSIV 140 与 141），登记进视频中断资源的第 3、4 项（`driver/video.h` 的 `RKG_VID_IRQ_AV1`、`RKG_VID_IRQ_AV1_MMU`，登记数组共十项）。表里只有 vdec0 一对时只登记两项，行为与并入 AV1 之前相同。
- AV1 的两路中断在 ISR 分支接入之前不会被认领；AV1 单元没有上电时不会有中断。

## 编码核 0/1 的四块窗口与六路中断

两个编码核（VEPU580）各占一块寄存器窗口、一路中断，各自的 IOMMU 还有一块组窗口、两路中断（组 0 与组 1）。与 vdec0 的做法相同：基址与长度登记在已知视频窗口表里，识别之后只建映射、不访问寄存器；中断只登记资源信息。编码单元尚未接入 ISR，寄存器的访问规则与后续接入见编码平台各文档（`docs/video/platform/`）。

- 测试表的 `_CRS` 在 AV1 的 VSI IOMMU 之后放第 11～14 块内存：编码核 0 `Memory32Fixed (ReadWrite, 0xFDBD0000, 0x00006000)`、编码核 0 的 IOMMU 组窗口 `Memory32Fixed (ReadWrite, 0xFDBDF000, 0x00000080)`、编码核 1 `Memory32Fixed (ReadWrite, 0xFDBE0000, 0x00006000)`、编码核 1 的 IOMMU 组窗口 `Memory32Fixed (ReadWrite, 0xFDBEF000, 0x00000080)`。组 0 与组 1 在窗口的 `+0x00` 与 `+0x40`，`0x80` 盖住两组。基址与长度取设备树的 venc0/venc1 与它们的 iommu 节点 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4990]。`tools/build-ssdt.ps1` 核对这四块。
- 四块窗口由 `driver/video_venc_calc.h` 的 `RkgVidVencCalcWinFromRes` 识别（`driver/video_calc.h` 的已知窗口表登记四个基址，vdec0 的识别不把它们报为未知）。识别与忽略规则和 vdec0 相同：长度不足的块不识别、写一行 `W`（文案与 vdec0 的相同，实际长度在行里可见）；同一基址出现多块时取第一块长度足够的；基址不在已知窗口表里的块由 vdec0 的识别按未知块报出，这里不重复报。
- 识别成立时按 vdec0 的写法映射（`MmMapIoSpaceEx`，NOCACHE，`driver/video_hw.c` 的 `RkgVidWinMapFromRes`），各自写一行 `I` 日志：`video: window venc0 <pa>/<len> from the ACPI resource list`、`video: window venc0 iommu …`、`video: window venc1 …` 与 `video: window venc1 iommu …`。映射失败只写一行 `W`，设备仍然正常启动。拆除设备时，四块映射与 GPU 寄存器窗口、vdec0 窗口、AV1 的两块窗口一起解除（`driver/video_hw.c` 的 `RkgVidUnmapAll`）。
- 六路中断是 `_CRS` 里第 5～10 路视频中断（GSIV 133、131、132、136、134、135），登记进视频中断资源的第 5～10 项（`driver/video.h` 的 `RKG_VID_IRQ_VENC0`、`RKG_VID_IRQ_VENC0_MMU0`、`RKG_VID_IRQ_VENC0_MMU1`、`RKG_VID_IRQ_VENC1`、`RKG_VID_IRQ_VENC1_MMU0`、`RKG_VID_IRQ_VENC1_MMU1`，登记数组共十项）。表里只有 vdec0 与 AV1 的四路时只登记四项，行为与并入编码核之前相同。
- 编码核的六路中断在 ISR 分支接入之前不会被认领；编码单元没有上电时不会有中断。

## 开发板验证

验证装上带视频窗口的测试表后 GPU 设备仍正常启动、显示不受影响。表带 vdec0 一块窗口的是旧测试表，带 AV1 两块窗口的是新测试表；两步的第 1、2 条与显示窗口的两行相同。放表与开机失败时的恢复见[首次安装](../../setup/first-install/README.md)与[恢复脚本](../../setup/recovery/README.md)。

1. 安装驱动包与测试 ACPI 表（`tools/install-gpu.ps1` 把 `ACPITABL.DAT` 放进 `System32`），重启。
2. GPU 设备正常启动，两个口显示桌面（Linkr 截图）。
3. 内核日志有三行，显示窗口两行的取值与没有视频窗口的表相同：

   - `video: window vdec0 00000000fdc38000/800 from the ACPI resource list`
   - `start device: display windows from the ACPI resource list: ...`
   - `start device: gamma LUT window from the ACPI resource list: ...`

   新测试表另有六行 AV1 与编码核的窗口识别行：

   - `video: window av1 00000000fdc70000/800 from the ACPI resource list`
   - `video: window av1 iommu 00000000fdca0000/600 from the ACPI resource list`
   - `video: window venc0 00000000fdbd0000/6000 from the ACPI resource list`
   - `video: window venc0 iommu 00000000fdbdf000/80 from the ACPI resource list`
   - `video: window venc1 00000000fdbe0000/6000 from the ACPI resource list`
   - `video: window venc1 iommu 00000000fdbef000/80 from the ACPI resource list`

4. 内核日志有视频中断的登记，触发方式为 level：先写一行路数，再按单元各写一行。新测试表十路齐全：

   - `video: interrupt resources: 10 video interrupt(s) of 14 interrupt resource(s); one line per unit follows`
   - `video: interrupt resources: vdec0 (index …): vdec0 gsiv 127 (translated vector …, level), iommu gsiv 128 (translated vector …, level)`
   - `video: interrupt resources: av1 (index …): av1 gsiv 140 (translated vector …, level), av1 iommu gsiv 141 (translated vector …, level)`
   - `video: interrupt resources: venc0 (index …): venc0 gsiv 133 (translated vector …, level), venc0 iommu0 gsiv 131 (translated vector …, level), venc0 iommu1 gsiv 132 (translated vector …, level)`
   - `video: interrupt resources: venc1 (index …): venc1 gsiv 136 (translated vector …, level), venc1 iommu0 gsiv 134 (translated vector …, level), venc1 iommu1 gsiv 135 (translated vector …, level)`

   旧测试表（只有 vdec0 的一对）写路数行与 vdec0 一行：

   - `video: interrupt resources: 2 video interrupt(s) of 6 interrupt resource(s); one line per unit follows`
   - `video: interrupt resources: vdec0 (index …): vdec0 gsiv 127 (translated vector …, level), iommu gsiv 128 (translated vector …, level)`

   启动成功行里的中断资源数：没有视频窗口的表是 4，带 vdec0 的表是 6，带 AV1 的两块窗口的表是 8，带编码核四块窗口的新表是 14（`start device: OK (…, N interrupt resources, …)`）。间隔 60 秒读两次 `gpudiag state`：`NotOurs` 与 `WhileOff` 不因这些路增长，说明它们没有未被认领的中断。
5. 表加载失败（开不了机或 GPU 设备消失）时，在 Armbian 运行 `tools/recover.sh remove-ssdt`，把 `ACPITABL.DAT` 挪出 `System32` 后重启，退回没有这张表的启动方式。

上电与读寄存器的后续步骤写在 PMU 与 CRU，需要有人在场，见[上电与时钟的测试](../../../video/platform/power-clock/testing.md)的"开发板测试"。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/video_calc.h` | 已知视频窗口表与识别的纯判定（`RkgVidCalcWinFromRes`） |
| `driver/video_av1_calc.h` | AV1 两块窗口的识别（`RkgVidAv1CalcWinFromRes`） |
| `driver/video_venc_calc.h` | 编码核 0/1 与两组 IOMMU 共四块窗口的识别（`RkgVidVencCalcWinFromRes`） |
| `driver/video.h` | 视频状态字段（`GPU_VIDEO`：vdec0、AV1 与编码核的窗口映射、窗口在位标志、单元状态）与十路中断的登记字段（`IrqResCount`、`IrqGsiv`、`IrqLevel`、`IrqVector`） |
| `driver/device.c` | `GpuParseResources` 只做分派：视频中断逐路交 `RkgVidIrqResource`、循环前后调 `RkgVidIrqResBegin` 与 `RkgVidIrqResReport`、显示判定之后调 `RkgVidWinMapFromRes`；拆除路径调 `RkgVidUnmapAll` |
| `driver/video_hw.c` | 识别之后的映射（`RkgVidWinMapFromRes`）与解除映射（`RkgVidUnmapAll`）、视频中断的登记（`RkgVidIrqResource`）与登记行（`RkgVidIrqResReport`） |
| `driver/dispout_regs.h` | 前 7 块内存的显示窗口判定（`RkgDispCalcWinFromRes`） |
| `driver/rk_res_desc.h` | 资源描述符 `RKG_DISP_RES` 与显示窗口总数 `RKG_DISP_RES_WIN_TOTAL`（视频识别从第 8 块内存起按基址查表） |
| `driver/rk_hw_map.h` | DP0 与 `vop_mmu` 两块窗口的基址：视频识别把它们视为已知块，不记为未知块 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）、[采集驱动](../../../hdmi-rx/capture/README.md)（`HRX-CAP`）
<!-- docs-tree:deps:end -->
