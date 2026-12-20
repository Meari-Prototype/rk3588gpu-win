---
id: INS-ACPI-GPU
title: GPU 设备节点
paths:
  - acpi/gpu0-ssdt.asl
  - driver/device.c
  - driver/dispout_core.c
  - driver/vopmmu.c
  - driver/vopmmu.h
  - tools/build-ssdt.ps1
---
# GPU 设备节点

测试 ACPI 表在 `\_SB` 下声明 GPU 设备 `ACPI\RKCP3005\0`。GPU 内核驱动靠这个节点取得寄存器窗口与中断资源；显示控制器、HDMI 控制器、PHY 与视频单元 vdec0 的窗口也在这里。

## 职责

- 声明设备标识：`_HID` `RKCP3005`、`_UID` 0、`_CCA` 0。
- 声明现行表的二十三块寄存器窗口：GPU 寄存器、VOP2、HDMI0、HDMI1、PHY0、PHY1、VOP2 Gamma 查找表、vdec0、AV1 解码器与其 VSI IOMMU、编码核 0/1 与其 IOMMU 组、vdec1、VDPU121、rkjpegd、VEPU121、DP0、VOP2 的 IOMMU、RGA3 两核与 IEP2。
- 声明三十一路中断：GSIV 124、125、126、188、127、128、140、141、133、131、132、136、134、135、129、130、151、150、161、162、154、153、156、155、158、157、160、159、146、147、149，都是 `Level`、`ActiveHigh`、`Exclusive`。
- 声明两个常开内存域 PMU1 与 CRU，再用它们实现六个方法。

资源逐个的值与方法返回值见 [reference.md](reference.md)。检查方法见 [testing.md](testing.md)。

本节点也在 GPU 温控区 `\_TZ.TZG0` 的 `_TZD` 中。该区与固件 TZ00 共用 `\_SB.TADC`，封装温度超过 85 °C 后，Windows 经被动散热接口限制 GPU 性能；对象与换表步骤见 [ACPI 表](../README.md#GPU%20温控区)。

- 第 7 块是 VOP2 Gamma 查找表 `0xFDD95000`/`0x1000`，驱动装 Gamma 表用它。六块内存的表没有这一块，驱动按固定地址自映射；旧表一块时全部自映射（`driver/dispout_regs.h` 的 `RkgDispCalcWinFromRes`）。
- 第 8 块是视频单元 vdec0 的寄存器窗口 `0xFDC38000`/`0x800`，驱动按基址识别，仅建映射、不访问寄存器（`driver/video_calc.h` 的 `RkgVidCalcWinFromRes`）。并入视频之前的表没有这一块，不做视频识别，行为与并入前相同。
- 第 19 块是 DP0（USB-C 口的 DisplayPort 输出控制器）的窗口 `0xFDE50000`/`0x4000`，驱动按基址与长度认它并交给显示目标 2。
- 第 20 块是 VOP2 的 IOMMU（设备树 `vop_mmu`）的寄存器窗口 `0xFDD97E00`/`0x200`（两组，组 1 在 `+0x100`），驱动按基址与长度认这一块；缺块或长度不足时按固定地址自映射（`driver/vopmmu.h` 的 `RkgVopMmuCalcWinFromRes`）。映射之后打开与关闭分页都经这一块：接管时打开两组，停机交回时按确认结果先换窗口再关分组；接管与交回各读一次两组寄存器写一行 `vopmmu:` 探测日志。视频窗口的识别把这一块视为已知块，不报"未知块"。
- 第 21、22 块是 RGA3 两个核的窗口 `0xFDB60000`/`0x1000` 与 `0xFDB70000`/`0x1000`（块内 `+0xF00` 是该核的 IOMMU），驱动按基址识别，仅建映射、不访问寄存器（`driver/video_calc.h` 的 `RkgVidCalcWinFromRes`）。
- 第 23 块是最后并入的 IEP2 窗口 `0xFDBB0000`/`0x1000`，盖住单元、性能计数 `0x600`～`0x61C` 与 `+0x800` 的 IOMMU；驱动按基址识别并建一块映射，不访问寄存器。

## 表的身份

- 产物改名 `ACPITABL.DAT`，放到 `System32\`，由 Windows 开机加载。
- 脚本按表头认表：签名 `SSDT`、OEM ID `RKCP  `、OEM Table ID `RKGPU   `（`tools/build-ssdt.ps1`、`tools/install-gpu.ps1`、`tools/recover.sh`）。
- 板上同一时间只能有一张 `ACPITABL.DAT`。已有另一张表时备份并停下，不覆盖（`tools/install-gpu.ps1`）。
- 表只新增 `\_SB.GPU0`（另有 `HRX0`、`USBC` 与温控区 `\_TZ.TZG0`），不重复定义固件 DSDT 里已有的对象。
- 旧表（旧显示路径用，已退役）里还有 `\_SB.DSP0`；新表没有 `DSP0` 与 `RKCP3006`（`tools/build-ssdt.ps1` 的断言）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不写 `_STA` | 缺省即"存在且启用" | 写一个恒回 `0x0F` 的 `_STA` | `acpi/gpu0-ssdt.asl` 未声明 `_STA` |
| 不写 `_PS0/_PS3/_INI/_DEP/_RST` | 当设备进入 D0 时，Windows 会自动调用电源方法。结果等于开机自动上电，违反"开机路径不访问 GPU"。因此表里不写这些方法。 | 用 `_PS0` 做开机上电 | `acpi/gpu0-ssdt.asl` 只声明六个方法 |
| 上电缺省由驱动直写 PMU/CRU，ASL 方法只作对照 | 驱动能自己控制每一步并记日志；走方法时门铃寄存器通路在开发板上不可靠 | 上电全部走 `CKDV/CLKE/PWON` | 维护者决定 |
| 四个共有设备不使用 `External` 与 `_DEP`，不调 SCMI | 设备自身不依赖固件；温控区仅条件依赖 `\_SB.TADC`；音频表的四个音频节点用方法式 `_DEP`，只在 `CondRefOf` 成立的分支里引用 `\_SB.DMA2`。BL31 不应答 SCMI 的 MBOX0 门铃寄存器，误调会长时间阻塞 ACPI | 让 GPU 上电依赖固件 SCMI | `acpi/gpu0-ssdt.asl` 与 `tools/build-ssdt.ps1` 的逐块检查 |
| 用 WSL 的 iasl 编译 | WDK 的 `asl.exe` 把 `External` 调用编掉，退出码仍为 0 | 用 WDK 的 `asl.exe` | `tools/build-ssdt.ps1` 用 `iasl` |
| 表头固定 OEM ID `RKCP  `、OEM Table ID `RKGPU   ` | 装机与恢复脚本靠这两个字段认出"本项目的表" | 用编译器的缺省表头 | `acpi/gpu0-ssdt.asl` 的 `DefinitionBlock` 参数 |
| 显示窗口放进 `GPU0`，不新建别的节点 | 显示侧由 GPU 内核驱动接管，一个节点给全部资源 | 保留 `DSP0` 再让两个驱动共用窗口 | 维护者决定 |

## 设备枚举的系统前提

- 本节点的 `_CRS`（现行表）有二十三块寄存器窗口与三十一路中断，不含帧缓冲，POST 判定因此落到"总线类型是 ACPI"这一条。
- 被判 POST 的后果、全局 POST 开关的取值与读取时机、装普通变体之前要做的准备，见[适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md)与[构建变体](../../../kmd/lifecycle/build-variants/reference.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 上电、门控与频率的实际序列 | [上电与时钟](../../../kmd/hw-access/power-clock/README.md) |
| 中断的屏蔽、ISR 与 DPC | [中断与 DPC](../../../kmd/hw-access/interrupts/README.md) |
| 显示控制器节点的退役 | [显示控制器节点](../display-node/README.md) |
| 显示窗口为什么并进来 | [显示资源并入 GPU 节点](../merge-display/README.md) |
| 表的编译成包与签名 | [构建与打包](../../package/build/README.md)、[签名](../../package/signing/README.md) |
| 放表、换表与开机失败时的恢复 | [首次安装](../../setup/first-install/README.md)、[恢复脚本](../../setup/recovery/README.md) |
| 温控区、传感器依赖与 Windows 降频请求 | [ACPI 表](../README.md#GPU%20温控区)、[温度与降频](../../../kmd/power/thermal/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `acpi/gpu0-ssdt.asl` | `Scope (\_SB)` 内的 `Device (GPU0)` 整块 |
| `driver/device.c` | `GpuParseResources` 的内存窗口与中断受理，Gamma 来源日志 |
| `driver/dispout_core.c` | 显示窗口来源、Gamma 映射与端口表基址 |
| `driver/vopmmu.c` | vop_mmu 寄存器窗口的映射与只读探测（识别的纯函数在 `driver/vopmmu.h`） |
| `tools/build-ssdt.ps1` | 编译成 `ACPITABL.DAT` 并逐项核对，见 [testing.md](testing.md) |

## 依赖与被依赖

- 依赖：GPU 温控区位于系统预定义作用域 `\_TZ`，与固件 `\_SB.TZ00` 共用 `\_SB.TADC`；传感器不存在时返回空依赖，温控区没有越限通知。`GPU0`、`HRX0`、`USBC`、`WWS0` 四个设备本身不依赖固件对象、不调 SCMI；音频节点另依赖 `\_SB.DMA2`（方法式 `_DEP`，固件没有该设备时为空包）。
- 被依赖：[上电与时钟](../../../kmd/hw-access/power-clock/README.md) 的 ACPI 对照路径，只在请求带 `RK3588GPU_F_USE_ACPI` 时走（`driver/acpi.c`）。
- 被依赖：`gpudiag acpi` 按名字调本节点的方法，供手工核对（`tools/gpudiag.ps1`）。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [reference.md](reference.md) | `_CRS` 与两个内存域的逐项值、六个方法的参数与返回值、资源映射的来源。 |
| [testing.md](testing.md) | `tools/build-ssdt.ps1` 的参数、检查分组与判据。 |
