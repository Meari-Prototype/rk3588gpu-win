# GPU 设备节点的资源与方法

本文件逐项列出 `Device (GPU0)` 声明的资源、两个内存域的字段和六个方法的返回值。这样声明的理由见 [README.md](README.md#设计选择)。

## 资源

| 资源 | 值 | 依据 |
|---|---|---|
| GPU 寄存器窗口 | `Memory32Fixed (ReadWrite, 0xFB000000, 0x00200000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VOP2 主寄存器 | `Memory32Fixed (ReadWrite, 0xFDD90000, 0x00004200)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| HDMI0 控制器 | `Memory32Fixed (ReadWrite, 0xFDE80000, 0x00020000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| HDMI1 控制器 | `Memory32Fixed (ReadWrite, 0xFDEA0000, 0x00020000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| HDPTX PHY0 | `Memory32Fixed (ReadWrite, 0xFED60000, 0x00010000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；`[参考: edk2-rk3588-pr/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:901]` |
| HDPTX PHY1 | `Memory32Fixed (ReadWrite, 0xFED70000, 0x00010000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；`[参考: edk2-rk3588-pr/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:902]` |
| VOP2 Gamma 查找表 | `Memory32Fixed (ReadWrite, 0xFDD95000, 0x00001000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| vdec0 窗口 | `Memory32Fixed (ReadWrite, 0xFDC38000, 0x00000800)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| AV1 解码器窗口 | `Memory32Fixed (ReadWrite, 0xFDC70000, 0x00000800)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| AV1 的 VSI IOMMU 窗口 | `Memory32Fixed (ReadWrite, 0xFDCA0000, 0x00000600)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 0（VEPU580）窗口 | `Memory32Fixed (ReadWrite, 0xFDBD0000, 0x00006000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 0 的 IOMMU 组窗口 | `Memory32Fixed (ReadWrite, 0xFDBDF000, 0x00000080)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；组 0、组 1 在 `+0x00`、`+0x40` |
| 编码核 1（VEPU580）窗口 | `Memory32Fixed (ReadWrite, 0xFDBE0000, 0x00006000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 1 的 IOMMU 组窗口 | `Memory32Fixed (ReadWrite, 0xFDBEF000, 0x00000080)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；组 0、组 1 在 `+0x00`、`+0x40` |
| vdec1 窗口 | `Memory32Fixed (ReadWrite, 0xFDC48000, 0x00000800)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；link、function 段与两组 IOMMU（`+0x700`、`+0x740`） |
| VDPU121 窗口 | `Memory32Fixed (ReadWrite, 0xFDB50000, 0x00001000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；VEPU2 编码段 `+0x000`、VDPU121 解码段 `+0x400`、IOMMU `+0x800`、清缓存寄存器 `+0xC10`；`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4578-4625]` |
| rkjpegd 窗口 | `Memory32Fixed (ReadWrite, 0xFDB90000, 0x00000500)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；寄存器 `+0x000`～`+0x0A4`、IOMMU `+0x480`～`+0x4BF`（设备树 `jpegd` 的 `reg` 只有 `0x400`）；`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4738]` |
| VEPU121 窗口 | `Memory32Fixed (ReadWrite, 0xFDBA0000, 0x00010000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；四个 JPEG 编码核共用一块，核 n 的寄存器组 `+n×0x4000`、IOMMU 组 `+0x800`、清缓存寄存器 `+0xC10`（设备树每核 `reg` 长 `0x400`，`+0xC10` 在它之外）；`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4747-4881]` |
| DP0 窗口 | `Memory32Fixed (ReadWrite, 0xFDE50000, 0x00004000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；USB-C 口的 DisplayPort 输出控制器，显示目标 2 用它；`[参考: linux/dts/rk3588-base.dtsi:1838-1841]` |
| vop_mmu 寄存器窗口 | `Memory32Fixed (ReadWrite, 0xFDD97E00, 0x00000200)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；VOP2 的 IOMMU（设备树 `vop_mmu`）两组寄存器，组 0 在 `+0x000`、组 1 在 `+0x100`，各 `0x100`；`[参考: linux/dts/rk3588-base.dtsi:1690-1699]` |
| RGA3 核 0 窗口 | `Memory32Fixed (ReadWrite, 0xFDB60000, 0x00001000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；同一个窗口里有核 0 的单元与它的 IOMMU（`+0xF00`，长 `0x100`）；`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4679]` |
| RGA3 核 1 窗口 | `Memory32Fixed (ReadWrite, 0xFDB70000, 0x00001000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；同一个窗口里有核 1 的单元与它的 IOMMU（`+0xF00`，长 `0x100`）；`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4680-4703]` |
| IEP2 窗口 | `Memory32Fixed (ReadWrite, 0xFDBB0000, 0x00001000)` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；盖住单元（设备树 `reg` 长 `0x500`）、性能计数 `0x600`～`0x61C` 与 IOMMU（`+0x800`，长 `0x100`；手册的寄存器到 `0x828`）；`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4915]` |
| job 中断 | GSIV 124（SPI 92），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| mmu 中断 | GSIV 125（SPI 93），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| gpu 中断 | GSIV 126（SPI 94），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| vop 中断 | GSIV 188（SPI 156），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| vdec0 中断 | GSIV 127（SPI 95），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| vdec0 的 IOMMU 中断 | GSIV 128（SPI 96），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| AV1 解码器中断 | GSIV 140（SPI 108），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| AV1 的 IOMMU 中断 | GSIV 141（SPI 109），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 0 中断 | GSIV 133（SPI 101），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 0 的 IOMMU 组 0 中断 | GSIV 131（SPI 99），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 0 的 IOMMU 组 1 中断 | GSIV 132（SPI 100），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 1 中断 | GSIV 136（SPI 104），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 1 的 IOMMU 组 0 中断 | GSIV 134（SPI 102），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| 编码核 1 的 IOMMU 组 1 中断 | GSIV 135（SPI 103），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| vdec1 中断 | GSIV 129（SPI 97），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| vdec1 的 IOMMU 中断 | GSIV 130（SPI 98），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VDPU121 解码器中断 | GSIV 151（SPI 119），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；SPI 119 在设备树里与 AVS+ 共用，本板的 AVS+ 节点是 `disabled` |
| VDPU121 的 IOMMU 中断 | GSIV 150（SPI 118），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| rkjpegd 中断 | GSIV 161（SPI 129），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| rkjpegd 的 IOMMU 中断 | GSIV 162（SPI 130），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 0 的中断 | GSIV 154（SPI 122），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 0 的 IOMMU 中断 | GSIV 153（SPI 121），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 1 的中断 | GSIV 156（SPI 124），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 1 的 IOMMU 中断 | GSIV 155（SPI 123），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 2 的中断 | GSIV 158（SPI 126），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 2 的 IOMMU 中断 | GSIV 157（SPI 125），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 3 的中断 | GSIV 160（SPI 128），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| VEPU121 核 3 的 IOMMU 中断 | GSIV 159（SPI 127），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS` |
| RGA3 核 0 的中断 | GSIV 146（SPI 114），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；同时是核 0 与它的 IOMMU 的中断，只登记一路 |
| RGA3 核 1 的中断 | GSIV 147（SPI 115），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；同时是核 1 与它的 IOMMU 的中断，只登记一路 |
| IEP2 的中断 | GSIV 149（SPI 117），`Level`、`ActiveHigh`、`Exclusive` | `acpi/gpu0-ssdt.asl` 的 `_CRS`；同时是 IEP2 与它的 IOMMU 的中断，只登记一路 |
| PMU1 域 | `SystemMemory` `0xFD8D8000`，长 `0x300` | `acpi/gpu0-ssdt.asl` 的 `OperationRegion (PMUR)` |
| CRU 域 | `SystemMemory` `0xFD7C0000`，长 `0x910` | `acpi/gpu0-ssdt.asl` 的 `OperationRegion (CRUR)` |

- GSIV = GIC SPI + 32。
- `_CCA` 为 0，表示非一致设备；设备树里没有 `dma-coherent`。
- 三十一路中断的顺序就是驱动认中断的索引顺序：job、mmu、gpu、vop、vdec0 的解码核、vdec0 的 IOMMU、AV1 解码器、AV1 的 IOMMU、编码核 0、编码核 0 的 IOMMU 组 0、组 1、编码核 1、编码核 1 的 IOMMU 组 0、组 1、vdec1 的解码核、vdec1 的 IOMMU、VDPU121 的解码器、VDPU121 的 IOMMU、rkjpegd、rkjpegd 的 IOMMU、VEPU121 核 0 与它的 IOMMU、核 1 与它的 IOMMU、核 2 与它的 IOMMU、核 3 与它的 IOMMU、RGA3 核 0 与它的 IOMMU、核 1 与它的 IOMMU、IEP2 与它的 IOMMU。前三个进 `Irq[]`，第四个与第五～三十一个只登记资源信息（`driver/device.c` 的 `GpuParseResources`）。视频单元的二十七路见[视频资源并入 GPU 节点](../merge-video/README.md)与[中断分派的设计](../../../video/platform/interrupts/design.md)。
- 每条线的屏蔽与 ISR 用法见[中断与 DPC](../../../kmd/hw-access/interrupts/README.md)。
- 新表在 GPU 寄存器窗口之后给六块显示窗口。驱动用资源映射这六块，GRF 与 CRU 仍按固定地址自映射（`driver/dispout_core.c`）。
- 表里放 VOP2 Gamma 查找表（第 7 块），驱动装 Gamma 表用它。
- 表里放 vdec0 窗口（第 8 块）、AV1 的两块窗口（第 9、10 块）、编码核 0/1 的四块窗口（第 11～14 块）、vdec1 窗口（第 15 块）、VDPU121 窗口（第 16 块）、rkjpegd 窗口（第 17 块）与 VEPU121 窗口（第 18 块），驱动按基址识别并只建映射，不访问寄存器；窗口内的段与 IOMMU、识别规则见[视频资源并入 GPU 节点](../merge-video/README.md)。
- 表里放 DP0 窗口（第 19 块，排在 VEPU121 窗口之后、第一个中断之前）。驱动按基址与长度认这一块，不依赖块序号，映射给显示目标 2（USB-C 口的 DisplayPort 输出）；视频窗口的识别把它视为已知块，不报未知块，也不为它建视频映射。识别与映射见 [DP 输出控制器的设计](../../../usbc-dp/output/controller/design.md)。
- 表里放 vop_mmu 的寄存器窗口（第 20 块，排在 DP0 窗口之后、第一个中断之前）。驱动按基址与长度认这一块（`0xFDD97E00`、长不小于 `0x200`，两组在 `+0x000` 与 `+0x100`），不依赖块序号；缺块或长度不足时按固定地址 `0xFDD97E00`/`0x200` 自映射并写一行 `W`，映射失败时设备仍然正常启动。映射之后打开与关闭分页都经这一块：接管时打开两组，停机交回时按确认结果先把各窗口换回固件地址再关分组；接管与交回各读一次两组各五个寄存器（`DTE_ADDR`、`STATUS`、`INT_MASK`、`INT_STATUS`、`AUTO_GATING`）与 VOP2 主窗 `+0x24`，写一行 `vopmmu:` 日志。视频窗口的识别（`driver/video_calc.h` 的 `RkgVidCalcWinFromRes`）把它视为已知块，与 DP0 一块的做法相同，不写"未知块"的 `W` 行。识别纯函数是 `driver/vopmmu.h` 的 `RkgVopMmuCalcWinFromRes`，映射与探测在 `driver/vopmmu.c`。
- 表里放 RGA3 两核的窗口（第 21、22 块，排在 vop_mmu 窗口之后、第一个中断之前）：核 0 `0xFDB60000/0x1000`、核 1 `0xFDB70000/0x1000`，每块同时盖住核的单元与它的 IOMMU（`+0xF00`，长 `0x100`）。驱动按基址识别并各建一块映射，不访问寄存器（两个核的电源域可能断电）。
- 表里放 IEP2 的窗口（第 23 块，排在 RGA3 两核之后、第一个中断之前）：`0xFDBB0000/0x1000`，盖住单元、性能计数 `0x600`～`0x61C` 与 `+0x800` 的 IOMMU（长 `0x100`）。驱动按基址识别并建一块映射，不访问寄存器（`PD_VDPU` 可能断电）。设备树的 `reg` 与 IOMMU 节点各只声明 `0x500` 与 `0x100`，本表给一块 `0x1000` 才能同时盖住两者。

## 显示窗口的资源映射

驱动按资源表的描述符顺序收下第 1～7 块内存。第 1 块是 GPU 寄存器窗口，第 2～6 块依次是 VOP2、HDMI0、HDMI1、PHY0、PHY1，第 7 块是 VOP2 Gamma 查找表（`driver/device.c` 的 `GpuParseResources`）。内存块多于 7 块时，前 7 块照此判定，第 8 块起的内存块交给视频窗口的识别，不再判为不合格（识别规则见[视频资源并入 GPU 节点](../merge-video/README.md)）。

| 情况 | 驱动的处理 | 日志 |
|---|---|---|
| 一块内存（旧表） | 显示侧按固定地址自映射，与新表之前相同 | `start device: display windows self-mapped at fixed addresses (older table: 1 memory resource); gamma LUT self-mapped at ...` |
| 六块内存 | 五块显示窗口用资源基址与长度，Gamma 用固定地址 `0xFDD95000` | `start device: gamma LUT window self-mapped at fixed address ... (6 memory resources: the table has no gamma window)` |
| 七块内存 | 五块显示窗口与 Gamma 都用资源基址与长度 | `start device: gamma LUT window from the ACPI resource list: ...` |
| 八块及以上内存 | 前 7 块按七块内存的规则判定，六块显示窗口都取自资源；第 8 块起按基址识别视频窗口，识别与日志见[视频资源并入 GPU 节点](../merge-video/README.md) | 与七块内存相同；识别出视频窗口时另写各自的 `video: window <名字> <pa>/<len> from the ACPI resource list`（`vdec0`、`av1`、`av1 iommu`、`venc0`、`venc0 iommu`、`venc1`、`venc1 iommu`、`vdec1`、`vdpu121`、`jpegd`、`jpege`、`rga3 core0`、`rga3 core1`、`iep2`） |
| 个数、类型或长度不符 | 不越界读；写出第一个不合格资源的序号、类型、长度，再按固定地址自映射 | `start device: resource N type T length 0xL: expected 6 or 7 memory resources (1 GPU + 5 display windows + optional gamma), got M display windows; ...` |

- 判定是纯函数 `RkgDispCalcWinFromRes`，输入是资源表的描述符顺序与类型（`driver/dispout_regs.h`）。
- 第 7 块要紧跟 PHY1，长度不小于 `0x1000`；不足时整表按固定地址处理。
- 资源长度小于驱动实际映射的长度时按固定地址处理，不按资源映射。
- `GRF`（`0xFD5A4000` / `0xFD5A8000` / `0xFD5E0000` / `0xFD5E4000`）与 `CRU`（`0xFD7C0000`）、`PMU1CRU`（`0xFD7F0000`）不在资源表里，仍自映射（`driver/dispout_hdptx.c`）。

## 两个内存域的字段

两个 `Field` 都是 `DWordAcc`、`NoLock`、`WriteAsZeros`。

| 字段 | 偏移 | 含义 |
|---|---|---|
| `BISC` | `0x10C` | `BUS_IDLE_SFTCON0`，bit0 请求总线空闲，写时 bit16 为写使能 |
| `BIAK` | `0x118` | `BUS_IDLE_ACK0`，bit0 是空闲应答 |
| `BIST` | `0x120` | `BUS_IDLE_ST0`，bit0 为 1 表示已空闲 |
| `PGSC` | `0x14C` | `PWR_GATE_SFTCON0`，bit0 为 1 关、0 开，写时 bit16 为写使能 |
| `PGST` | `0x180` | `PWR_GATE_ST0`，bit0 为 1 表示已关；只记录，不作判据 |
| `RPST` | `0x290` | `BISR_STATUS4`，bit1 为 1 表示已上电 |
| `S158` | `0x578` | `CLKSEL_CON158`，`[4:0]` 分频、`[7:5]` 源、bit14 选 PVTPLL 路径 |
| `G066` | `0x908` | `GATE_CON66`，1 表示门关；bit1、bit4、bit6、bit7 是四个门 |
| `G067` | `0x90C` | `GATE_CON67`，只留作诊断，方法里不写 |

## 方法

六个方法都声明为 `Serialized`。

| 方法 | 参数 | 返回值 |
|---|---|---|
| `PWST` | 无 | 1 = `PD_GPU` 已上电，0 = 断电 |
| `CLKE` | 无 | `GATE_CON66` 的门关位，0 = 全开 |
| `CLKD` | 无 | `GATE_CON66 & 0xD2`，返回 0xD2 表示四个门都关 |
| `CKDV` | 1 | `CLKSEL_CON158 & 0x40FF`，期望等于参数；5 对应 198 MHz |
| `PWON` | 无 | 0 成功，1 上电超时，2 空闲应答超时，3 空闲状态超时 |
| `PWOF` | 无 | 0 成功，1 下电超时，2 空闲应答超时，3 空闲状态超时 |

- 每个超时是 1000 次 `Stall(10)`，约 10 ms。
- `PWON` 的前提：`vdd_gpu_s0` 有电，`CKDV` 与 `CLKE` 已做。
- `PWOF` 的前提：GPU 已停止、没有未完成的访存，时钟仍开。
- 驱动只在请求带 `RK3588GPU_F_USE_ACPI` 时采用这些方法。上电顺序 `CKDV(5)` → `CLKE` → `PWON`，下电 `PWOF` → `CLKD`（`driver/acpi.c`）。
- 手工调用用 `gpudiag acpi <NAME> [arg ...]`，最多 4 个整数参数，目标固定为 `\_SB.GPU0`（`tools/gpudiag.ps1`）。
