---
id: VID
title: 视频编解码
paths: []
---
# 视频编解码

本大模块让程序用芯片里的视频单元解码与编码。D3D11 视频接口解码 H.264、HEVC Main/Main10、VP9 profile 0/2 与 AV1 Main，10 位输出把紧凑 10 位转成 P010，视频处理器把解码输出与其它输入合成到桌面格式；D3D12 视频接口与 Vulkan 视频接到同一组视频单元；硬件编码由本项目的硬件 MFT 与 D3D12 视频编码提供。视频开关缺省打开，逐项条件见[函数表与能力](d3d11-video/caps/reference.md)，开发板结果见各子模块的 testing.md。硬件、Linux 驱动与 Windows 接口的事实见[硬件视频解码与编码](../external/rk3588-video/README.md)；各视频单元的寄存器窗口、中断、IOMMU、电源域、时钟与复位见[视频单元的硬件事实](platform/platform.md)。

## 现状：程序放视频时走哪条路

| 程序 | 用的接口 | 本 GPU 上现在的结果 | 依据 |
|---|---|---|---|
| 接口（本项目的 D3D11 视频接口） | `ID3D11VideoDevice`、`ID3D11VideoContext` | 四种格式的解码、10 位输出与视频处理器（8 路叠层、颜色空间、缩放、旋转、镜像、alpha、bob 去隔行、四项滤镜、9 种输入与 6 种输出）都在开发板上通过：解码寄存器库经 D3D11 解码的切片 H.264、HEVC、VP9、AV1 四项通过 （开发板实测） | 见 [D3D11 视频接口](d3d11-video/README.md) |
| Chrome（H.264、VP9、AV1、HEVC） | Chromium 的 `D3D11VideoDecoder`，直接用 D3D11 视频接口 | 硬件解码：720p 短片 H.264、HEVC、AV1 普通播放与 VP9、AV1 的 MSE 播放都选 `D3D11VideoDecoder`，帧数与视频单元作业数都达标，页错误增量 0 （开发板实测） | 见[视频应用的测试](testing/apps/testing.md) |
| Edge（HEVC） | `VDAVideoDecoder` 调 MFT，要装商店的 HEVC 扩展 | 开发板是 IoT LTSC，没有商店；HEVC 短片播放报 `media_error_4`，0 帧 （开发板实测） | `[网页: 同上 StaZhu][推断]` |
| Edge（其它格式） | 与 Chrome 相同 | H.264 普通播放、VP9 与 AV1 的 MSE 播放选 `D3D11VideoDecoder`，读数达标 （开发板实测） | 见[视频应用的测试](testing/apps/testing.md) |
| Media Player 等 MF 程序 | 解码 MFT + D3D11 视频接口 | 驱动报告 H.264 解码配置，MF 的 H.264 解码器预期可用本设备硬件解码；Media Player 的自动化运行没有等到可见的播放窗口，结果未判定 | `[网页: https://learn.microsoft.com/en-us/windows/win32/medfound/supporting-direct3d-11-video-decoding-in-media-foundation]` |
| 视频会议、WebRTC、录屏（编码） | 硬件 MFT、D3D12 视频编码 | WebRTC 的 H.264：关掉浏览器沙箱时 Chrome 与 Edge 都用本项目的硬件编码，编码帧数与编码作业数达标；沙箱打开时沙箱的签名策略不装载编码 DLL，退回软件 OpenH264。Edge 经 D3D12 视频编码（`D3D12VideoEncodeAccelerator`）编码；这一路的读数还不达标：编码作业数少于编码帧数的九成，或接收端解码帧数不够。录屏经 Sink Writer 在 D3D11 设备管理器下选中硬件 MFT 时，录出的首末帧不是输入画面 （开发板实测） | `[网页: https://cobalt.googlesource.com/cobalt/+/08336faa599332e3e3bf29b7ad38ef023018b55e/third_party/chromium/media/gpu/windows/media_foundation_video_encode_accelerator_win.cc][网页: https://support.microsoft.com/en-gb/windows/what-hardware-do-i-need-to-record-xbox-game-clips-on-windows-10-86acc559-b393-ecbd-7728-f3e725b5ae36]` |

- 开发板实测：板上有系统自带的 H.264 解码器 `msmpeg2vdec.dll`。
- 开发板上软件解码的 CPU 占用与 4K 帧率没有测过。同 CPU 的 Linux 数据：Chromium 软件解 4K AV1 约 400% CPU，硬件解约 58% 单核 `[网页: https://forum.armbian.com/topic/61497/]`。

## 一帧视频从程序到硬件

下表是 Windows 规定的分工。"由谁实现"一列写本项目要提供的部分。

| 层 | 做什么 | 由谁实现 | 依据 |
|---|---|---|---|
| 程序里的解码器（MFT、Chromium） | 解析码流，填 DXVA 参数结构与片数据，管理参考帧 | 系统或浏览器 | `[网页: learn.microsoft.com 同上]` |
| D3D11 运行时 | 把 `ID3D11VideoDevice`、`ID3D11VideoContext` 的调用转成 D3D11 视频 DDI | 系统 | `[SDK: um/d3d10umddi.h:3957-4040]` |
| D3D 用户态驱动 | 报 profile 与配置；把 DXVA 结构换成视频单元的寄存器值；经 WDDM 提交 | 本项目 | `[SDK: um/d3d10umddi.h:3790-3817]` |
| GPU 内核驱动 | 在视频节点上收提交、写寄存器、等中断、报完成 | 本项目 | `[SDK: shared/d3dkmdt.h:1952-1965][推断]` |
| 视频单元 | 解码或编码，经自己的 IOMMU 读写内存 | 硬件 | `[参考: linux/dts/rk3588-base.dtsi:1400-1486]` |

- 解码输出是 NV12 或 P010 纹理。GPU 取样、dwm 合成用同一份内存，不拷贝 `[推断]`。
- 硬件编码不经 D3D11 DDI，由厂商的硬件 MFT 提供 `[SDK: um/d3d10umddi.h:438]`。

## 与其他大模块的接口

| 模块 | 关系 | 依据 |
|---|---|---|
| D3D 用户态驱动 › 加载与适配器 | 视频函数表经 `RetrieveSubObject` 取，只在 D3D11.1 DDI 里有；11.1 接口缺省上报（`RK_UMD_D3D11=0` 可关），视频函数表已实现 H.264 路径（见[D3D11 视频接口](d3d11-video/README.md)） | `[SDK: um/d3d10umddi.h:7097-7105、:7173-7176]`；见[设备创建与功能等级](../d3d-umd/loading/device-creation/README.md) |
| D3D 用户态驱动 › 资源与格式 | 解码输出要 NV12、P010 资源；用户态驱动已建 NV12、P010、YUY2、AYUV 四种视频格式资源（单份分配、按平面视图），panfrost 的格式表（`pan_screen.c`）能取样 | — |
| GPU 内核驱动 › 调度与提交 | 视频可用且硬件调度没有生效时报告 2 个节点，节点 1 是视频解码（`DXGK_ENGINE_TYPE_VIDEO_DECODE`）；AV1 单元另上电成功时报告 3 个节点，节点 2 是 AV1 解码（VDPU981）；否则仅有 3D 节点 0。视频可用指 `VideoEnable` 没有设（缺省开）、为 1 或 2，且视频单元上电成功。见[节点与上下文](engine/nodes/README.md) | — |
| GPU 内核驱动 › 显存管理 | 进程 GPU 地址 48 位（`RkgQaiGpuMmuCaps`），视频单元的 IOMMU 只有 32 位 | `[网页: https://github.com/torvalds/linux/blob/master/drivers/iommu/rockchip-iommu.c]` |
| 安装与发布 › ACPI 表 | GPU 节点收 1～7 块内存：第 1 块是寄存器窗口，第 2～6 块是显示窗口，第 7 块是 Gamma；1 块的旧表记 I 日志并自映射；6 或 7 块按资源表取；其它个数记 W 日志并自映射。视频单元的寄存器窗口与中断并进同一个 GPU 节点，排在 Gamma 窗口之后，驱动按基址识别 | 见 [GPU 节点的 ACPI 表](../install/acpi/gpu-node/reference.md)、[视频资源并入 GPU 节点](../install/acpi/merge-video/README.md)（`INS-ACPI-MVID`） |
| 显示输出 › 扫描与翻页 › 多平面叠加 | 视频直接上叠加平面要求表面在可扫描内存段 | 见 [显存管理](../kmd/memory/README.md)，`[推断]` |

## 下级模块

<!-- docs-tree:begin -->
- [D3D11 视频接口](d3d11-video/README.md)（`VID-D11V`）
- [D3D12 视频](d3d12-video/README.md)（`VID-D12V`）
- [解码寄存器库](decode-regs/README.md)（`VID-REG`）
- [D3D9 视频](dxva2/README.md)（`VID-D9V`）
- [硬件编码与 MFT](encode/README.md)（`VID-ENC`）
- [视频引擎与调度](engine/README.md)（`VID-ENG`）
- [视频 IOMMU](iommu/README.md)（`VID-MMU`）
- [视频单元平台](platform/README.md)（`VID-PLAT`）
- [视频测试与验证](testing/README.md)（`VID-TEST`）
- [Vulkan 视频](vulkan-video/README.md)（`VID-VKV`）
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| DXVA | DirectX 视频加速。程序解析码流，把参数结构与片数据交给驱动 |
| MFT | Media Foundation 变换，系统媒体管线里的编解码组件；硬件 MFT 由厂商提供 |
| 视频节点 | GPU 适配器上类型为视频解码或编码的引擎节点，任务管理器按类型显示 |
| NV12、P010 | 4:2:0 两平面格式，8 位与 16 位容器里的 10 位 |
