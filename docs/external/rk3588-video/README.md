# RK3588 视频单元

视频编解码大模块驱动 RK3588 里独立于 GPU 的视频单元，向程序提供 D3D11 视频解码接口与硬件编码。本文件记录调研得到的硬件、Linux 驱动与 Windows 接口的事实：寄存器窗口与中断、电源域与时钟、IOMMU、Linux 驱动与许可证、D3D11 视频 DDI 与 Media Foundation、编码、专利。程序现在用的解码路径见[视频编解码的现状](../../video/README.md#现状：程序放视频时走哪条路)。

- 文档号：`EXT-VPU`。
- 使用这些事实的模块是[视频编解码](../../video/README.md)。该模块的职责、边界、依赖与代码落点写在那里；本文件不写本项目驱动的做法。
- 本文件引用的 SDK 头文件是 `d3d10umddi.h` 与 `d3dumddi.h`，来自 WDK NuGet 包（`%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\Include\10.0.26100.0\`）；编译电脑的 `Windows Kits` 里没有这两个文件。
- WDK 里没有 `d3d11umddi.h`；D3D11 的 DDI 都在 `d3d10umddi.h`。
- 设备树取自 `ref/linux/dts/rk3588-base.dtsi`（torvalds/linux master）。
- RGA3 二维加速的寄存器与约束见 [RGA3](rga3.md)。

## 视频单元

本表的中断号按 GIC SPI 写；同一中断在 ACPI 表里写 GSIV 号，GSIV = GIC SPI + 32，可由 GPU0 SSDT 的四路中断核对：job、mmu、gpu、vop 在设备树是 SPI 92、93、94、156，在 SSDT 里是 GSIV 124、125、126、188 `[参考: linux/dts/rk3588-base.dtsi:459-461、:1635][参考: acpi/gpu0-ssdt.asl:56-59]`。

| 单元 | 编码格式与上限 | 寄存器窗口 | 中断 SPI | 电源域 | IOMMU | 依据 |
|---|---|---|---|---|---|---|
| vdec0、vdec1（VDPU381） | H.264 8K30；HEVC、VP9、AVS2 8K60；单核 HEVC 7680×4320@30 | `0xfdc38000`、`0xfdc40000`，各含 link 0x100、function 0x500、cache 0x100 | 95、97 | `PD_RKVDEC0`、`PD_RKVDEC1` | `+0x700`、`+0x740` 各 0x40；SPI 96、98 | `[参考: linux/dts/rk3588-base.dtsi:1400-1462][网页: https://www.cnx-software.com/2021/12/16/rockchip-rk3588-datasheet-sbc-coming-soon/][网页: https://lkml.iu.edu/hypermail/linux/kernel/2512.2/09684.html]` |
| av1d（VDPU981） | AV1 4K60 | `0xfdc70000` 长 0x800 | 108 | `PD_AV1` | `0xfdca0000` 长 0x600，Verisilicon IOMMU 1.2；SPI 109 | `[参考: linux/dts/rk3588-base.dtsi:1464-1486]` |
| vpu121（VDPU121） | MPEG-1/2、VC-1、VP8 1080p60 | `0xfdb50000` 长 0x800 | 119 | `PD_VDPU` | `0xfdb50800`；SPI 118 | `[参考: linux/dts/rk3588-base.dtsi:1244-1263]` |
| vepu121 ×4 | JPEG 编码 | `0xfdba0000` 起，每个间隔 0x4000；厂商寄存器长 0x400（组内 184 个寄存器），清缓存 `+0xc10`；驱动映射 `0xfdba0000`/0x10000 一块 | 122、124、126、128 | `PD_VDPU` | 各自 `+0x800` 长 0x40；SPI 121、123、125、127 | `[参考: linux/dts/rk3588-base.dtsi:1320-1398][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4747-4881][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:79]` |
| rga3 核 0、核 1（RGA3） | 二维加速：缩放、颜色转换、旋转与镜像 | `0xfdb60000`、`0xfdb70000`，各 0x1000（单元与它 `+0xf00` 的 IOMMU）；驱动映射两块 | 114、115 | `PD_RGA30`、`PD_RGA31` | 各自 `+0xf00` 长 0x100；与所属单元共用中断 114、115 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703][参考: logs/board-ref/armbian/dmesg-full.txt:1416-1418]` |
| iep2（IEP） | 去隔行与图像增强；厂商在 RK3588 上只用 IEP2 模式 | `0xfdbb0000` 长 0x1000（单元 `reg` 长 0x500、性能计数 `0x600`～`0x61c` 与它 `+0x800` 的 IOMMU）；驱动映射一块 | 117 | `PD_VDPU` | `0xfdbb0800` 长 0x100；与所属单元共用中断 117（GSIV 149） | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4915][参考: logs/board-ref/armbian/interrupts-full.txt:35]` |
| rkvenc0、rkvenc1（VEPU580） | H.264、HEVC 8K30 | `0xfdbd0000`、`0xfdbe0000` 各 0x6000 | 101、104 | `PD_VENC0`、`PD_VENC1` | `+0xf000`、`+0xf040`；SPI 99/100、102/103 | `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/arch/arm64/boot/dts/rockchip/rk3588s.dtsi]` |
| jpegd | JPEG 解码，4K | `0xfdb90000` 长 0x400 | 129 | `PD_VDPU` | `0xfdb90480`；SPI 130 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4731][网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/arch/arm64/boot/dts/rockchip/rk3588s.dtsi][网页: https://github.com/rockchip-linux/mpp/blob/develop/osal/mpp_soc.c]` |

- 主线设备树没有编码器、JPEG 解码器、AVS+ 解码器与 IEP2 的节点，这几行取自瑞芯微厂商内核。
- IEP2 的版本寄存器 `IEP_VERSION_INFO`（`0x054`）开发板读到 `0x20075708`：`[31:28]` 为 2，与手册复位值 `0x20000000` 的大版本相同。上电后未写寄存器时 `WORK_MODE`、`STATUS`、`INT_STS`、`INT_RAW_STS` 都读到 0。
- VEPU121 四个核的时钟：设备树写 `aclk_jpeg_encoder0..3` 594 MHz、`hclk_jpeg_encoder0..3`；这两个时钟的父时钟是 `aclk_vdpu_low_pre` 与 `hclk_vdpu_root`，`aclk_vdpu_low_root` 选 400M 源（`clk_400m_src` 396 MHz），开发板实测 `aclk_jpeg_encoder0..3` 396 MHz、`hclk_jpeg_encoder0..3` 198 MHz，设备树的 594 MHz 达不到 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1680-1682、:1694-1701、:2350-2357]`。
- VEPU121 的门控位：`GATE_CON(44)` bit10、12、14（核 0～2 的 `aclk_jpeg_encoder`）与 bit11、13、15（`hclk_jpeg_encoder`），核 3 的两根在 `GATE_CON(45)` bit0、1 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2350-2357、:1694-1701]`；复位线 `SOFTRST_CON(44)` bit10～15（核 0～2 的 A、H）与 `SOFTRST_CON(45)` bit0、1（核 3）`[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:463-472]`。
- VEPU121 每核上电后未写寄存器时的读数（开发板实测，四核相同）：中断与状态 `0x1B4` 为 `0x00001000`（bit12 为 1），编码控制 `0x19C` 与码流长度 `0x0D4` 为 `0x00000000`；复位与清中断之后三者都读到 0，清缓存寄存器 `0xC10` 读到 `0x00000000`。
- `jpege-ccu` 节点没有 `reg`，只声明 `compatible = "rockchip,vpu-jpege-ccu"`：厂商的核间调度 CCU 是软件上的任务分配，没有自己的寄存器窗口 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:2438-2442]`。
- 厂商设备树的 vdec1 在 `0xfdc48000`，主线写 `0xfdc40000`。本项目采用 `0xfdc48000`：开发板上 Armbian 厂商内核的 `/proc/iomem` 有 `fdc48700-fdc4873f` 与 `fdc48740-fdc4877f` 两段 IOMMU。各视频单元的窗口以[视频单元的硬件事实](../../video/platform/platform.md)为准 `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/arch/arm64/boot/dts/rockchip/rk3588s.dtsi][参考: linux/dts/rk3588-base.dtsi:1434]`。
- AV1 上限另有两种说法：主线驱动注释到 7680×4320，Linux 7.1.3 上报 4096×2304 `[网页: https://lists.infradead.org/pipermail/linux-rockchip/2023-May/038492.html][网页: https://forum.armbian.com/topic/61497]`。
- 解码核的工作 SRAM 在 `system_sram2`（`0xff001000`）：vdec0 0x78000，vdec1 0x77000 `[参考: linux/dts/rk3588-base.dtsi:3508-3524]`。
- 设备树标注的频率：vdec 的 axi 800 MHz、core 600、cabac 600、hevc_cabac 1000；AV1 400 `[参考: linux/dts/rk3588-base.dtsi:1410-1413、:1469-1470]`。
- 复位线：vdec 五根，AV1 四根 `[参考: linux/dts/rk3588-base.dtsi:1416-1418、:1474]`。

### 电源域与时钟

| 域 | 编号 | 父域 | 依据 |
|---|---|---|---|
| `PD_VCODEC` | 13 | VD_VCODEC 根 | `[参考: linux/dts/rk3588-base.dtsi:903-908；ref/linux/soc/rk3588-power.h:29]` |
| `PD_RKVDEC0`、`PD_RKVDEC1` | 14、15 | VCODEC | `[参考: linux/dts/rk3588-base.dtsi:910-928]` |
| `PD_VENC0`、`PD_VENC1` | 16、17 | VCODEC；VENC1 在 VENC0 下 | `[参考: linux/dts/rk3588-base.dtsi:929-950]` |
| `PD_VDPU` | 21 | VD_LOGIC 根；还管 JPEG、IEP、RGA2 | `[参考: linux/dts/rk3588-base.dtsi:954-984]` |
| `PD_AV1` | 23 | VDPU | `[参考: linux/dts/rk3588-base.dtsi:987-994]` |

- 视频域与 GPU 用同一组 PMU 寄存器（`pwr 0x14c`、`status 0x180`、`req 0x10c`、`idle 0x120`、`ack 0x118`），各域的位见 `pm-domains.c` 的表 `[参考: linux/soc/pm-domains.c:1327-1337、:1541-1554]`。GPU 内核驱动已映射这块寄存器，写法动不到别的域，做法见[电源与时钟](../../kmd/hw-access/power-clock/platform.md)。
- `PD_VCODEC` 要电源 `vdd_vdenc_s0`（PMIC dcdc-reg4，设备树标 always-on、boot-on）`[参考: linux/soc/pm-domains.c:1327；ref/linux/soc/rk3588-rock-5b-5bp-5t.dtsi:744-755]`。Windows 下 UEFI 是否打开它未确认。
- 时钟在 CRU：VDPU 根 `[参考: linux/soc/clk-rk3588.c:1677-1683]`，vdec 的 ca、hevc_ca、core `[参考: linux/soc/clk-rk3588.c:1625-1633]`，门控链 `CLKGATE_CON(40)`、`(41)`、`(44)`、`(48)`、`(68)` `[参考: linux/soc/clk-rk3588.c:2430-2442]`。
- `ACLK_VDPU_ROOT` 由 vdec、AV1、JPEG、RGA2、IEP 共用 `[参考: linux/soc/clk-rk3588.c:2430-2442]`。

### IOMMU

- vdec、vpu121、vepu121 用瑞芯微 IOMMU 第 2 版（`rockchip,rk3568-iommu`）`[参考: linux/dts/rk3588-base.dtsi:1256、:1423]`。
- 两级表，各 1024 项，4 KB 页；IOVA 32 位，`[31:22]` 目录项、`[21:12]` 页表项 `[网页: https://github.com/torvalds/linux/blob/master/drivers/iommu/rockchip-iommu.c#L73-L76]`。
- 第 2 版表项能放 40 位物理地址 `[网页: https://github.com/torvalds/linux/blob/master/drivers/iommu/rockchip-iommu.c#L189-L195]`。
- 寄存器：`DTE_ADDR 0x00`、`STATUS 0x04`、`COMMAND 0x08`、`PAGE_FAULT_ADDR 0x0C`、`ZAP_ONE_LINE 0x10`、中断四个 `0x14～0x20`、`AUTO_GATING 0x24` `[网页: https://github.com/torvalds/linux/blob/master/drivers/iommu/rockchip-iommu.c#L34-L43]`。
- vdec 的 IOMMU 在解码器内部，解码器复位会清掉映射，复位后要重新编程 `[网页: https://collabora.com/news-and-blog/news-and-events/rk3588-and-rk3576-video-decoders-support-merged-in-the-upstream-linux-kernel.html]`。
- AV1 的 Verisilicon IOMMU 格式不同；主线驱动到 2026-04 仍在评审 `[网页: https://lists.infradead.org/pipermail/linux-rockchip/2026-April/070092.html]`。

## Linux 驱动与许可证

| 驱动 | 覆盖 | 状态 | 许可证 | 依据 |
|---|---|---|---|---|
| 主线 rkvdec | VDPU381 的 H.264、HEVC | 2026-02 公布合入；多核未做；HEVC 要新的参考集控制 | GPL-2.0 | `[网页: https://collabora.com/news-and-blog/news-and-events/rk3588-and-rk3576-video-decoders-support-merged-in-the-upstream-linux-kernel.html]` |
| 主线 hantro | AV1、VDPU121、VEPU121 | AV1 已在主线；没有 IOMMU 驱动时 4K 靠 CMA | GPL-2.0 | `[网页: https://lists.infradead.org/pipermail/linux-rockchip/2023-May/038492.html][网页: https://forum.armbian.com/topic/61497]` |
| 厂商内核 MPP 驱动 | 全部单元 | 厂商 BSP 在用 | `GPL-2.0+ OR MIT` | `[网页: https://github.com/rockchip-linux/kernel/blob/develop-6.1/drivers/video/rockchip/mpp/mpp_rkvdec2.c]` |
| MPP 用户态 | 全部单元的寄存器生成 | 只接受厂商内核的 `mpp_service` | Apache-2.0 与 MIT 两种；`osal/mpp_soc.c` 为 `Apache-2.0 OR MIT`，`hal_h264d_vdpu34x.c` 与 JPEG 编码取表的 `hal/common/jpeg/hal_jpege_hdr.c`、`hal/vpu/jpege/hal_jpege_base.c` 为 Apache-2.0，生成文件保留许可头 | `[网页: https://github.com/rockchip-linux/mpp/tree/develop/LICENSES][网页: https://github.com/rockchip-linux/mpp/blob/develop/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c][网页: https://github.com/rockchip-linux/mpp/blob/develop/mpp/hal/common/jpeg/hal_jpege_hdr.c]` |

- 本项目按 MIT 开源：GPL-2.0 的代码只能阅读，不能把代码复制进本项目；`GPL-2.0+ OR MIT` 与 `Apache-2.0 OR MIT` 可按 MIT 取用；Apache-2.0 的文件随包分发要保留许可头。
- ROCK 5B 上主线 HEVC 的一致性：JCT-VC-HEVC_V1 146/147 `[网页: https://lkml.iu.edu/hypermail/linux/kernel/2512.2/09684.html]`。

## Windows 接口

### D3D11 视频 DDI

| 项 | 内容 | 依据 |
|---|---|---|
| 取函数表 | `CreateDevice` 的出参 `ppfnRetrieveSubObject`；子 ID 2 取 `D3D11_1DDI_VIDEODEVICEFUNCS`，WDDM 2.0、2.1、2.4 另有子 ID | `[SDK: um/d3d10umddi.h:7097-7116、:7175]` |
| 解码函数 | profile 计数与枚举、`CheckVideoDecoderFormat`、配置计数与枚举、缓冲类型与信息、建与销毁、扩展、`BeginFrame`、`SubmitBuffers`、`EndFrame` | `[SDK: um/d3d10umddi.h:3957-3972、:3790-3817]` |
| 结构 | 解码器描述（GUID、宽高、输出格式）、配置、开始帧、提交缓冲描述 | `[SDK: um/d3d10umddi.h:3099-3184]` |
| 缓冲类型 | 图像参数 1、逆量化矩阵 5、片控制 6、码流 7、胶片颗粒 9 | `[SDK: um/d3d10umddi.h:2133-2146]` |
| 解码缓冲 | 运行时用 `CreateResource` 建，带有 `DecoderBufferType`，绑定 `D3D11_DDI_BIND_DECODER` | `[SDK: um/d3d10umddi.h:2182-2184、:348]` |
| 格式能力 | `CheckFormatSupport` 报告 `DECODER_OUTPUT`、`VIDEO_PROCESSOR_INPUT/OUTPUT` | `[SDK: um/d3d10umddi.h:431-433]` |
| 要求 | WDDM 1.2 起，D3D10 及以上硬件必须实现；HLK 项 `DX11 Video Decode FeatureLevel 9`、`DX11 VideoProcessing` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/d3d11-video-playback-improvements]` |
| D3D9 的 DXVA2 | `pfnCreateDecodeDevice` 等在 D3D9 用户态 DDI 里 | `[SDK: um/d3dumddi.h:3311-3318]` |

### DXVA profile

| 格式 | profile GUID | 参数结构 |
|---|---|---|
| H.264 | `D3D11_DECODER_PROFILE_H264_VLD_NOFGT` `[SDK: um/d3d11.h:10039]` | `DXVA_PicParams_H264` `[SDK: um/dxva.h:727-798]` |
| HEVC | `HEVC_VLD_MAIN`、`HEVC_VLD_MAIN10` `[SDK: um/d3d11.h:10058-10059]` | `DXVA_PicParams_HEVC` `[SDK: um/dxva.h:1177-1279]` |
| VP9 | `VP9_VLD_PROFILE0`、`VP9_VLD_10BIT_PROFILE2` `[SDK: um/d3d11.h:10070-10071]` | `DXVA_PicParams_VP9` `[SDK: um/dxva.h:1451]` |
| AV1 | `AV1_VLD_PROFILE0` `[SDK: um/d3d11.h:10073]` | `DXVA_PicParams_AV1` `[SDK: um/dxva.h:1793]` |

- Chromium 选解码配置（旧版源码，当前版本未核实）：H.264 要 `ConfigBitstreamRaw == 2`（短片格式，片头由加速器解析）；VP9、AV1 要 1 `[网页: https://cobalt.googlesource.com/cobalt/+/08336faa599332e3e3bf29b7ad38ef023018b55e/third_party/chromium/media/gpu/windows/d3d11_video_decoder.cc]`。
- 主线为 VDPU381 加了 SPS 参考集表的控制 `[网页: https://lists.infradead.org/pipermail/linux-rockchip/2025-August/061142.html]`。`DXVA_PicParams_HEVC` 里只有参考集的个数和已推导的下标，没有表本身 `[SDK: um/dxva.h:1201、:1207、:1273-1275]`。DXVA 下能否解 HEVC 未确认。
- VDPU381 的 10 位输出是 NV15 还是 P010：未查到。DXVA 的 Main10 输出要 P010。

### Media Foundation

- 解码 MFT 报告 `MF_SA_D3D11_AWARE`，拓扑加载器交 `IMFDXGIDeviceManager`；MFT 枚举 profile 与配置，找不到时返回 `MF_E_UNSUPPORTED_D3D_TYPE`，改用软件解码 `[网页: https://learn.microsoft.com/en-us/windows/win32/medfound/supporting-direct3d-11-video-decoding-in-media-foundation]`。
- 输出是带 `D3D11_BIND_DECODER` 的纹理数组，每片一个解码输出视图 `[网页: https://learn.microsoft.com/en-us/windows/win32/medfound/supporting-direct3d-11-video-decoding-in-media-foundation]`。

### 浏览器

- Chrome 用 `D3D11VideoDecoder`：要 Windows 8 起、功能等级 11_0、`ID3D11VideoDevice`；不支持加密流；107 起 HEVC 缺省开 `[网页: https://cobalt.googlesource.com/cobalt/+/08336faa599332e3e3bf29b7ad38ef023018b55e/third_party/chromium/media/gpu/windows/d3d11_video_decoder.cc][网页: https://github.com/StaZhu/enable-chromium-hevc-hardware-decoding]`。
- Edge 的 HEVC 用 `VDAVideoDecoder` 调 MFT，要装 HEVC 扩展；MFT 不支持时自己退回软件 `[网页: https://github.com/StaZhu/enable-chromium-hevc-hardware-decoding]`。

## 编码

- D3D11 没有编码 DDI；`D3D11_1DDI_FORMAT_SUPPORT_VIDEO_ENCODER` 的含义是"可作硬件 MFT 的输入" `[SDK: um/d3d10umddi.h:438]`。
- Chromium 在 Windows 上枚举硬件 MFT 做 H.264 编码（WebRTC、远程桌面）`[网页: https://cobalt.googlesource.com/cobalt/+/08336faa599332e3e3bf29b7ad38ef023018b55e/third_party/chromium/media/gpu/windows/media_foundation_video_encode_accelerator_win.cc]`。
- mesa 的 `frontends/mediafoundation` 是微软写的编码硬件 MFT（MIT），建屏写死 D3D12 设备 `[参考: mesa/src/mesa-26.0.8/src/gallium/frontends/mediafoundation/mfd3dmanager.cpp:358-371]`。

## 专利与授权

维护者的决定：驱动向系统报告的解码能力默认只有 VP9、AV1；H.264、HEVC 由开关打开，与 mesa 的默认做法一致。开关与它的说明随 D3D11 视频接口一起实现，做法见[视频编解码](../../video/README.md)。

下面是做这个决定时依据的事实。

- H.264：Via LA 的 AVC 池按编解码产品收费，每年前 10 万台免 `[网页: https://www.via-la.com/licensing-2/avc-h-264/]`。
- HEVC：有 Via LA、Access Advance 等多个池与独立权利人 `[网页: https://via-la.com/?p=12449]`。
- AV1：AOMedia 发布免版税专利许可；Sisvel 另组池，称向硬件实现收费 `[网页: https://www.streamingmediaglobal.com/Articles/News/Featured-News/Sisvel-Announces-AV1-Patent-Pool-139634.aspx]`。
- mesa 的 `video-codecs` 选项缺省值是 `all_free`，只开免专利的格式（`meson.options`）；本项目构建传空值 `-Dvideo-codecs=`（`mesa/build.ps1`）。

## 本目录文件

- [README.md](README.md)：视频解码器与编码器、电源域、IOMMU，Linux 驱动与许可证，D3D11 视频与 Media Foundation 的接口，格式专利。
- [rga3.md](rga3.md)：RGA3 二维加速器的命令段、格式与字节序、缩放、色彩转换与叠加，三份参考的对照与本项目采用的一份。

## 术语

| 术语 | 定义 |
|---|---|
| VDPU381、VDPU981、VDPU121 | 瑞芯微第二代解码器、Verisilicon AV1 解码器、Hantro G1 类旧格式解码器 |
| VEPU580、VEPU121 | H.264/HEVC 编码器、JPEG 编码器 |
| IOVA | 视频单元经 IOMMU 看到的地址 |
| 短片格式 | DXVA 的片控制格式，只有片数据的位置，片头由硬件解析 |
| MPP | 瑞芯微的媒体处理平台：用户态库加厂商内核的 `mpp_service` 驱动 |
| NV15 | 紧凑 10 位的 4:2:0 两平面格式 |
