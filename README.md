# rk3588gpu-win：RK3588 Mali-G610 的 Windows 显卡驱动

[English](README.en.md)

本项目为 RK3588 芯片的 Mali-G610 GPU 提供 Windows 11 ARM64 驱动。

> **声明**：受限于代码体量，尽管本仓库已经过多轮审查与测试，预计仍有大量边缘与特殊问题，有待社区检验后修复；维护者只能尽力而为。

> **免责声明**：`rk3588gpu-win` 是独立的社区项目，与瑞芯微（Rockchip）、Arm、Radxa 没有关联，也尚未经它们认可。RK3588、Mali、ROCK 5T 等名称仅用于说明适用的硬件，归各自的权利人所有。

| 项目 | 内容 |
|---|---|
| 开发板 | Radxa ROCK 5T |
| 操作系统 | Windows 11 IoT 企业版 LTSC 2024 ARM64（版本 26100）；Windows 11 专业版 26H2 ARM64（版本 26300） |
| UEFI 固件 | 上游 [edk2-porting/edk2-rk3588](https://github.com/edk2-porting/edk2-rk3588)；相关 PR 合并前，ROCK 5T 须使用维护者 fork 的 [`rock5t-gpu-win`](https://github.com/Meari-Prototype/edk2-rk3588/tree/rock5t-gpu-win) 分支自行构建，它是 `rock5t`（[#293](https://github.com/edk2-porting/edk2-rk3588/pull/293)）与 [#292](https://github.com/edk2-porting/edk2-rk3588/pull/292) 内存映射、[#291](https://github.com/edk2-porting/edk2-rk3588/pull/291) I2S0 MCLK、[#295](https://github.com/edk2-porting/edk2-rk3588/pull/295) 温控与 ROCK 5T 温控启用、FUSB302、RK806 关机断电的合并（编号均为 edk2-porting/edk2-rk3588 的 PR）。风扇在 4 ms 周期下低档不转，见 issue [#294](https://github.com/edk2-porting/edk2-rk3588/issues/294) |
| 社区驱动补丁 | 上游 [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers)；补丁合并前使用维护者 fork 的 [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) 分支，它在上游 master 上合并了 `csaudiork3x` 的 HDMI 插孔（[#64](https://github.com/worproject/Rockchip-Windows-Drivers/pull/64)）、DP0 音频（SPDIF_TX2，[#65](https://github.com/worproject/Rockchip-Windows-Drivers/pull/65)）、`pl330dma` 的外设请求号（[#66](https://github.com/worproject/Rockchip-Windows-Drivers/pull/66)）、`rk3xi2c` 的 DPC 修复（[#67](https://github.com/worproject/Rockchip-Windows-Drivers/pull/67)）与 `rk3588tsadc`（[#63](https://github.com/worproject/Rockchip-Windows-Drivers/pull/63)），括号里是各项单独提交给 worproject/Rockchip-Windows-Drivers 的 PR |
| 图形与计算接口 | D3D9、D3D10、D3D11、D3D12、Vulkan 1.4、OpenGL 4.6、OpenCL 3.0 |
| 状态 | 开发中。驱动使用测试签名，安装前须启用 Windows 测试模式。 |
| 模块索引 | [docs/README.md](docs/README.md)：各模块的现状、设计、接口、测试与排障 |

## 实机画面

以下截图均在 Radxa ROCK 5T 上用本驱动实机运行，经 Radxa Linkr 远程采集，画面底部一行是采集工具的状态栏；任务管理器显示 RK3588 GPU 的占用、显存与驱动版本。截图用的是快照发布前一天之内的开发构建（如 30.26.1226.2111），所以显示的版本号与发布的快照不同。

| D3D9 · VA-11 Hall-A | D3D11 · 空洞骑士：丝之歌 |
|:---:|:---:|
| ![D3D9 · VA-11 Hall-A](docs/images/showcase/d3d9-va-11-hall-a.jpg) | ![D3D11 · 空洞骑士：丝之歌](docs/images/showcase/d3d11-hollow-knight-silksong.jpg) |
| **D3D12 · 文明 VI** | **D3D12 · Minecraft 基岩版** |
| ![D3D12 · 文明 VI](docs/images/showcase/d3d12-civilization-vi.jpg) | ![D3D12 · Minecraft 基岩版](docs/images/showcase/d3d12-minecraft-bedrock.jpg) |
| **Vulkan · 幸福工厂** | **OpenGL · 杀戮尖塔** |
| ![Vulkan · 幸福工厂](docs/images/showcase/vulkan-satisfactory.jpg) | ![OpenGL · 杀戮尖塔](docs/images/showcase/opengl-slay-the-spire.jpg) |
| **H.264 8 位硬件解码 · VLC** | **HEVC Main 10 硬件解码 · VLC** |
| ![H.264 8 位硬件解码 · VLC](docs/images/showcase/h264-8bit-evangelion.jpg) | ![HEVC Main 10 硬件解码 · VLC](docs/images/showcase/hevc-main10-the-godfather.jpg) |

## 现已支持

句末标"（受限）"的功能尚有缺口，缺口写在[暂不支持](#暂不支持)或[已知限制](#已知限制)。开关见[开关](#开关)。

### 显示输出

- dwm 在 GPU 上合成整个桌面。
- 两个 HDMI 2.0 口均支持热插拔，最高输出 4K@60。
- USB-C 口经 DP 交替模式输出 DisplayPort（单流），显示器作为第三个显示器出现，这个口上的 USB 保持可用。Type-C 连接器驱动单独构建与安装。
- 分辨率按显示器的 EDID 提供，包括 48 Hz 模式；两个 HDMI 口另支持 1080i 一类隔行模式（受限）。
- 支持扩展模式与单屏显示。
- 支持复制模式。复制模式下不能开 HDR，原因见[已知限制](#显示输出-2)；第二个口没有叠加平面（受限）。
- 复制模式下两台显示器各用自己的分辨率与刷新率。分辨率与桌面不同的显示器由驱动缩放画面。
- 支持屏幕旋转。
- 两个 HDMI 口均支持硬件光标，包括复制模式。USB-C 的 DP 输出与旋转的屏幕由系统画软件光标。
- 系统设置的 Gamma 在两个 HDMI 口上生效。
- 系统下发的色彩变换矩阵（3×4）以 3D 查找表近似，在两个 HDMI 口上生效。
- HDMI 信息帧按显示器的 EDID 填写量化范围。
- 支持 DDC/CI：系统的显示器配置接口可调节外接显示器的亮度与对比度。
- 支持 10 位输出：显示器声明支持 10 位、10 位的字符率不超过 600 MHz 时输出 10 位，例如 4K@30；4K@60 输出 8 位，原因见[已知限制](#已知限制)。复制模式下两个口各按自己的显示器定位深。
- 支持 HDR10 输出，两个 HDMI 口与 USB-C 的 DP 输出都可以；4K@60 时为 8 位，复制模式下不能开，也不支持系统的自动颜色管理，见[已知限制](#显示输出-2)。
- 支持 YCbCr 4:4:4、4:2:2 与 4:2:0 输出。EDID 里只支持 4:2:0 的模式也列出。
- 全屏程序的画面以翻转方式直接送往显示器，不经 dwm 合成。
- 支持多平面叠加：每个 HDMI 口含桌面最多三个平面，叠加平面可以是 RGB，也可以是 NV12 与 YUY2 的视频（受限）。USB-C 的 DP 输出只有桌面一层。
- 实现了硬件翻转队列。开关 `HwFlipQueue` 缺省关闭，另要求硬件加速 GPU 调度生效（受限）。
- USB-C 的 DP 输出实现了可变刷新率（独立翻转时按帧刷新）：开关 `Vrr` 缺省打开，只对声明 Adaptive-Sync 的 DP 显示器生效；还没有在实际显示器上开启验证过，见[已知限制](#已知限制)。
- 支持立体 3D：显示器声明 3D 时，HDMI 口按 HDMI 1.4 帧封装输出立体主表面。
- 桌面复制与 Windows.Graphics.Capture 在直接翻转、独立翻转与多平面叠加打开时截到完整画面。
- 两个 HDMI 口与 USB-C 的 DP 输出均可输出音频；音频驱动要另装社区驱动，原因见[已知限制](#显示输出-2)。
- 内置虚拟显示器：缺省在两个 HDMI 口与 USB-C 的 DP 输出都没有接显示器时接替主显示器；也可设为设备启用就报告，作常驻的扩展屏。台数（1～4）、分辨率与刷新率可以配置。

### HDMI 输入

- HDMI 输入口收到的画面报告为 Windows 的视频采集设备，声音报告为录音设备，相机应用、OBS 与会议软件可以直接使用。

### 图形与计算接口

- 支持 D3D9。
- 支持 D3D10 与 D3D10.1。
- 支持 D3D11，报告功能等级 11_1，包括曲面细分。
- 支持 D3D11 的可选能力：平铺资源 Tier 1、着色器写模板参考值、任意阶段写视口与渲染目标下标、运行时着色器缓存、映射带 CPU 访问标志的默认资源、有类型 UAV 读的附加格式。
- 支持 D3D12，缺省报告功能等级 11_0，包括几何着色器、曲面细分与流输出。网格与放大着色器、采样器反馈与深度范围测试由计算或着色器模拟。
- D3D12 与 Vulkan 支持光线追踪：D3D12 报告层级 1.2（含不透明度微图与着色器执行重排，重排为空操作）；Vulkan 报告 `VK_KHR_acceleration_structure`、`VK_KHR_ray_query`、`VK_KHR_ray_tracing_pipeline`、`VK_EXT_opacity_micromap` 与 `VK_EXT_ray_tracing_invocation_reorder`。Mali-G610 没有专用的光追硬件，用计算模拟，性能低于有专用硬件的显卡。
- 系统组件 D3D11On12、D3D9On12、OpenCLOn12 与 PIX 的抓帧与回放在本驱动的 D3D12 上运行；装上兼容包后，原生的 OpenGL 与 Vulkan 驱动不被盖过。
- DirectML 示例与 ONNX Runtime 的 DirectML 后端在 GPU 上运行，结果与 CPU 一致。
- D3D 程序支持三种跨进程纹理共享：旧式句柄、NT 句柄、D3D11.1 扩展共享。D3D12 与 D3D11 可以互开对方经 NT 句柄共享的资源。
- 支持 Vulkan 1.4，包括几何着色器、曲面细分、网格着色器、稀疏绑定与驻留、协作矩阵。几何着色器、曲面细分与网格着色器由计算着色器模拟。满足 Vulkan Roadmap 2022 与 2024 档案；Roadmap 2026 档案除片元着色速率外都满足，见[已知限制](#GPU%20与图形接口)。
- Vulkan 窗口程序的画面不经 CPU，直接交给 dwm 合成。支持 HDR10 与 10 位交换链、全屏独占。
- 支持 OpenGL 4.6，经 zink 转为 Vulkan 执行：曲面细分由 Vulkan 驱动模拟，双精度由 zink 换成软件实现，见[已知限制](#GPU%20与图形接口)。OpenGL 程序可经 `WGL_NV_DX_interop2` 直接使用 D3D9、D3D11 的资源。
- 支持 OpenCL 3.0 与 OpenCL C 1.2（受限）。
- OpenCL 可与 D3D11、D3D10、D3D9 的 DXVA2 媒体表面、OpenGL 与 Vulkan 共享资源（D3D11、D3D10、D3D9 与 OpenGL 共享扩展在 Windows 上均缺省报告）。
- 原生 ARM64 程序、模拟运行的 x64 程序与经 WoW64 运行的 32 位 x86 程序均可使用 D3D、Vulkan、OpenGL 与 OpenCL。
- 硬件视频解码：H.264（含单色 4:0:0 与 High 10）、HEVC（Main 与 Main10）、VP9（profile 0 与 2）与 AV1 经 D3D11、D3D12 与 Vulkan 的视频接口解码，含 10 位输出与视频处理器；Media Foundation 可用它解码 H.264。
- MPEG-1/2、MPEG-4 Part 2、VP8 与 JPEG 经 D3D11 与 D3D12 的视频接口解码；摄像头与采集卡的 MJPEG 流经硬件 MJPEG 解码 MFT 解码。
- 硬件视频编码：H.264 与 HEVC 经 D3D12 与 Vulkan 的视频接口编码，码率控制有 CBR、VBR、CQP 与低延迟。Media Foundation 的硬件编码器（硬件 MFT）经 D3D12 视频接口使用编码核，生成驱动包时加 `-WithHmft` 才包含。
- 两个解码核与两个编码核：多个程序同时解码或编码时，作业分到两个核上并行执行；编码时一个核出错复位，另一个核正常工作。
- D3D9 程序经 DXVA2 使用硬件视频解码与 DXVA-HD 视频处理。
- Edge 与 Chrome（ARM64 版）的 WebGL、网页合成与 Canvas 使用 GPU 加速。
- Edge 的 WebGPU 经 D3D12 后端在 GPU 上运行，也可用启动参数改用 D3D11 后端。缺省设置的 Edge 不用本 GPU，见[已知限制](#已知限制)。
- llama.cpp 与 Ollama 的 Vulkan 后端在 GPU 上运行大模型推理。

### 调度与稳定性

- GPU 在两次 draw 或 dispatch 之间抢占正在执行的任务，优先执行 dwm 的合成任务。
- Vulkan 驱动把估计耗时超过 500 ms 的计算派发拆成多次提交，使每次提交短于系统的 2 秒超时（受限）。
- 单个程序的 GPU 任务超时或访问无效的 GPU 地址时，驱动只复位执行引擎，终止该程序的任务。桌面与其他程序继续运行（受限）。
- 系统内存不足时，驱动把暂不使用的显存交给系统，需要时取回。
- 支持硬件加速 GPU 调度。驱动缺省报告支持（开关 `HwSch` 缺省 1），是否启用由系统设置决定。
- Mali 硬件性能计数器可经诊断工具读出。开关 `HwCounters` 缺省关闭（受限）。

### 电源与温度

- GPU 频率按负载在 198、297、396、594 MHz 四档之间选择，空闲时为 198 MHz（受限）。
- GPU 温度达到 85 °C 时逐档降频，低于 83 °C 后逐档恢复。
- GPU 接入 Windows 的温控区：系统要求降频时，驱动按系统给的性能百分比限制 GPU 频率。越限通知依赖固件的 `\_SB.TADC` 与 `rk3588tsadc` 驱动：前者要固件带 edk2-rk3588 的 [#295](https://github.com/edk2-porting/edk2-rk3588/pull/295) 与 ROCK 5T 的温控启用（在 `rock5t-gpu-win` 分支里），后者是 Rockchip-Windows-Drivers 的 [#63](https://github.com/worproject/Rockchip-Windows-Drivers/pull/63)（在 fork 的 `rock5t` 分支里），见本文开头的表。
- 任务管理器显示 GPU 温度。

### 安装与虚拟化

- 升级驱动包时，安装脚本判定是否需要重启系统。不需要时只重启 GPU 设备。
- D3D 用户态驱动缺省为所有程序工作。驱动库目录中的拒绝名单 `rk_umd_deny.txt` 所列程序改用 WARP。
- Hyper-V 中的 Windows 来宾系统经 GPU 半虚拟化使用本 GPU，可运行 D3D11、Vulkan、OpenGL 与 OpenCL 程序。开关 `GpuPv` 缺省打开。
- WSL 2 中的 Linux 来宾系统经 GPU 半虚拟化使用本 GPU，可运行 Vulkan 程序与经 zink 的 OpenGL ES 程序。开关 `GpuPv` 缺省打开（受限）。

## 暂不支持

以下功能在开发或计划中。

### 显示输出

- EDID 的 DisplayID 扩展块。现不列出只在该块中声明的模式。
- 需要像素重复的模式，例如 1440 与 2880 宽的隔行格式。
- 复制模式下第二个口的叠加平面。
- 叠加平面缩小。Esmart 窗口的硬件能缩到 1/8，现驱动只报不缩小，缩小显示的视频改由合成完成。

### HDMI 输入

- 用开发板自己的另一个输出口作信号源（自环接法）。这种接法下 DDC 数据线被拉住，读不到 EDID；外接信号源正常。

### 图形、视频与计算

- OpenCL 一致性测试中未通过的功能。
- D3D11 与 OpenCL 的长计算派发拆分。
- Vulkan 间接派发与二级命令缓冲中计算派发的拆分。
- Vulkan 的几项可选能力：multiview 下的几何着色器与曲面细分、patch list 的图元重启、`transformFeedbackPreservesProvokingVertex`、到图像的间接拷贝、只有域着色器的管线。Vulkan 只报 1 条队列。
- D3D12 的几项可选能力：采样器反馈层级 1.0（现报 0.9）、平铺资源 Tier 2（现报 Tier 1）、多重采样的保留资源、受保护资源会话、wave MMA；D3D9 共享资源的无类型、BC 压缩与 X8B8G8R8 格式。
- 视频处理器的降噪、边缘增强、变形缩放、立体、亮度键、逆电视电影、帧率转换、HDR 元数据、xvYCC 与 HLG；IEP2 的场序检测。
- 视频格式：RGA3 写出 YUY2；JPEG 4:4:0 解码；H.264 的 4:2:2 解码（硬件支持，解码库未做）。
- 视频编码：B 帧、多参考、帧内刷新、L1T3、HEVC 长期参考与 Main10；D3D12 视频编码的 history buffers。Vulkan 视频编码只做 IDR 与 P 帧、一帧一片、一个参考；FFmpeg 的 `async_depth` 最大 14（DPB 共 16 槽，FFmpeg 占 `async_depth` + 2 个）。
- Vulkan 视频解码的分平面隔行图像；带胶片颗粒的 AV1 帧的 DPB 图像不写重建帧（参考解码不受影响，应用直接读这张图像时内容是旧的）。

### 内核驱动与平台

- 复位只终止出错的程序。现复位时刻仍有未完成任务的程序均丢失设备。
- 性能计数器接入 D3D、Vulkan 与系统的性能数据接口。
- 按负载调压。现电压固定为 750 mV：GPU 电压由 RK806 经 SPI2 供给，同一路还供 CPU 小核、DDR 与逻辑，写错整机断电。GPU 缺省 594 MHz，750 MHz 为可选档（早期有 2 次未解释的失败，之后 489 次没有复现）；1000 MHz 要 850 mV，能调压之后才开。
- 休眠。现映像能写盘，恢复时停在补丁 NVMe 小端口 `rk3588nvme` 的中断风暴，GPU 驱动的休眠恢复路径在开发板上还没有走到过。系统的休眠缺省关闭，本驱动不改这项设置。

### 虚拟化

- WSL 中 Linux 来宾系统的 X 与 Wayland 窗口表面（经 CPU 拷贝）。现来宾中没有 X 与 Wayland 服务；零拷贝做不到，见已知限制。
- WSL 中 Linux 来宾系统的桌面 OpenGL。现仅验证了经 zink 的 OpenGL ES。

## 已知限制

以下功能不实施、在 Windows 开放之前无法实施，或受开发板与手上的显示器所限无法验证。

### 显示输出

- HDMI 2.1 的 FRL 链路（4K@120、8K、4K@60 的 10 位 RGB）：HDMI 2.1 规范仅提供给签署保密协议的 HDMI 论坛成员与采用者，本项目无法取得许可。HDMI 论坛曾拒绝开源驱动实现 FRL。因此 4K@60 按 8 位输出，HDR10 也是 8 位，驱动对 10 位桌面做抖动。显示器只在 DisplayID 扩展块里声明的高刷新率模式（例如 Pixio 的 4K@144 与 4K@160）像素时钟超过 TMDS 的 600 MHz，同样输出不了。
- HDMI 的可变刷新率（VRR）与自动低延迟模式（ALLM）：4K 高刷新率要 FRL 链路，FRL 不实施；只在 TMDS 链路上做是半成品，因此不实施。显示器在 HDMI 口声明可变刷新率时（例如 Pixio 打开 FreeSync 后声明 48～160 Hz），驱动不用这些声明，HDMI 口按固定刷新率输出。HDMI 上的 FreeSync 是 AMD 的私有协议。
- USB-C 的 DP 输出的可变刷新率，以及呈现时长与周期帧中改 DP 口帧长的一组，没有在实际显示器上验证：驱动要求显示器的 EDID 为 1.4 版、声明连续频率、范围描述符只给范围，且 DPCD 声明 Adaptive-Sync。开发板上唯一的 DP 显示器不满足这些条件（EDID 1.3、连续频率位为 0），驱动对它不开可变刷新率。
- DP 多流（MST）与显示流压缩（DSC）：RK3588 的 DP 控制器不支持。USB4 上的 DP：开发板没有 USB4，只有 USB 3.0 与 DP 1.4 交替模式。
- HDMI-CEC：Windows 没有 CEC 的系统接口。
- eDP 与 MIPI-DSI 内置面板及其背光亮度：本项目没有对应的面板硬件，无法测试。
- 过扫描补偿、整数缩放与自定义分辨率：Windows 没有这些设置的系统界面，只有显卡厂商的控制面板提供；本项目没有控制面板。电视裁掉画面边缘时，在电视上选择 PC 模式或全像素模式。
- 复制模式的桌面分辨率大于较小一台显示器的最大分辨率：Windows 为复制模式选择桌面分辨率时，宽与高分别不超过两台显示器最大宽、最大高中的较小值。
- 复制模式下的 HDR：系统不给与别的目标共用一个源的目标打开高级颜色，复制模式下两台显示器都不能开 HDR。
- 桌面分辨率低于显示器原生分辨率时不按所选分辨率输出时序：驱动输出原生或相近的时序，由 GPU 缩放画面，因此所选的刷新率不生效。
- HDMI 与 DP 的音频驱动随驱动包安装：音频用社区音频驱动 `csaudiork3x`，它没有许可证文件，本项目不能随包再分发。驱动包缺省装带音频节点的测试 ACPI 表，音频驱动须另行安装。
- 硬件没有确认已停止时的内存回收：显示控制器待机没有回执、显示 MMU 拆表时仍有读者、HDMI 输入的 DMA 可能还在写时，相应的内存与工作项故意保留到重启，不交还系统，以免硬件写坏已经归还的内存；停设备时内核日志写出保留的次数。
- Windows 11 的自动颜色管理：系统要求 16 位整数或 16 位浮点的主表面，显示控制器只能扫描 8 位与 10 位。
- HDR10+ 与 Dolby Vision：动态 HDR 元数据格式要付费授权。
- 硬件翻转队列在发布的驱动包上不生效：发布包按 WDDM 3.0 声明，开发板的 Windows 11（26100）对这一档不允许硬件翻转队列，开关置 1 也不声明。按 WDDM 3.2 声明的测试包上系统允许，开发板判据全部通过。
- Miracast 无线投屏：开关 `PostComp` 置 1 后投屏能建立、画面正常，但一连上接收端，接收端的鼠标就把开发板的光标带得乱飘（Windows 自带的接收端把按 0～65535 归一化的位移填进 8 位相对鼠标报告），在接收端按 Win 键还与接收端本机的热键争抢。微软修好鼠标映射之后再继续。

### 内容保护

要求以下保护的视频无法播放。

- HDCP 链路加密：需要 DCP 的许可与设备密钥，其保密条款与开源冲突。
- OPM 输出保护：需要厂商许可，并须在驱动中内置证书。
- PlayReady 硬件 DRM：需要许可、可信执行环境与生产证书。
- 安全内存与 GPU 保护模式：要先改固件启动 OP-TEE 并划出安全内存，做了也没有能用它的已认证 DRM。

### 视频

- AV1 解码与规范逐位一致：开发板实测，VDPU981 对 shear 参数无效的扭曲照样扭曲、对缩放的参考帧仍做全局扭曲，另有未逐类定性的偏差；用到这些编码工具的码流（Argon 一致性码流的部分段）解出的画面有个别块与规范参照不同。驱动按规范写寄存器，无法补偿。
- 硬件没有的编解码格式：VC-1、AVS2、AVS+、H.263 解码；H.264 的 FMO 与 SP/SI 片；HEVC 的范围扩展与 12 位；VP9 的 profile 1、3 与 12 位；AV1 的 profile 1、2 与 12 位；JPEG 的 4 分量、12 位与算术编码；MPEG-4 的全局运动补偿与数据分割；超过解码单元尺寸上限的码流（例如宽 8440 的 HEVC、大于 4096×2304 或 tile 数超过 128 的 AV1）；AV1 与 VP9 编码。
- 码流损坏的检出：RK3588 上 H.264 与 HEVC 的 CABAC 出错检测由厂商用户态关闭（厂商代码只对 RK3588 写 0，没有写原因），本驱动写同样的值。片数据被改动或截断时解码单元仍解完整帧并报完成，D3D12 的解码状态报 0。
- D3D12 视频的运动估计：没有查到编码单元单独输出运动矢量的用法。
- 系统拍照流程使用硬件 JPEG 编码：按系统文档，硬件 JPEG 编码由相机驱动或相机厂商的编码组件在拍照流程中调用；本项目没有可接入开发板的实体相机，相机一侧的接入无法实现与测试。

### GPU 与图形接口

- 几何着色器、曲面细分、网格着色器与光线追踪的硬件执行：Mali-G610 没有这些单元。驱动用计算着色器模拟，性能低于有专用硬件的显卡。
- 双精度浮点（Vulkan、OpenCL、D3D11、D3D12 的可选能力）：Mali-G610 没有双精度硬件，软件模拟太慢。驱动不报告该能力。OpenGL 4.0 起要求的双精度由 zink 换成软件实现。
- 单个 draw、dispatch 或工作组在 GPU 上执行超过 2 秒：GPU 只能在两次 draw 或 dispatch 之间抢占，系统在 2 秒超时后复位 GPU。
- 整卡超时复位时所有程序丢失设备，包括 dwm：这是系统整卡复位的语义。驱动只在引擎复位不能恢复时才整卡复位。
- D3D11 平铺资源 Tier 2 与最小值、最大值过滤：Mali-G610 没有平铺资源 Tier 2 的硬件支持；D3D 运行时仅在 Tier 2 以上开放最小值与最大值过滤。
- 可编程采样位置（Vulkan `VK_EXT_sample_locations`、D3D12 `SetSamplePositions`）：开发板实测，硬件光栅化不按采样位置表取点。
- 可变速率着色（D3D12 可变速率着色、Vulkan 片元着色速率）、保守光栅化与光栅化有序视图：Mali-G610 没有对应的硬件，因此 Vulkan Roadmap 2026 档案不完整。
- 镜像重复寻址带纹理偏移时取错纹素：采样器为 `MIRRORED_REPEAT`、偏移的绝对值不小于图像尺寸时，Mali 硬件取到的纹素不对。这是 Arm 在 Vulkan 一致性测试豁免表里登记的硬件问题（豁免 4936，涉及 504 条用例）；豁免表按设备号精确匹配，本开发板报的 `0xa8670005` 不在表内，一致性测试结果里照实记为失败。驱动不在着色器里补正。
- 管线统计查询的部分字段：Mali 没有对应的计数器。像素着色器调用数取自遮挡通道的采样通过数，只是下界，被深度与模板测试丢掉的采样不算；不连续位恒为假。渲染目标数组的层号字段只有 8 位，一批最多 256 层。
- D3D12 三维平铺资源：三维标准块在 Mali 的两种纹理布局里都凑不成 4 KiB 整页，无法按块映射。
- D3D12 工作图、元命令、多节点与跨适配器、线性代数与协作向量：没有 GPU 端调度；元命令只给厂商专用算子用；多节点与跨适配器不适用于单 GPU；波内矩阵乘与协作向量要 Mali 第 11 代起的硬件，Mali-G610 是第 10 代。
- 光追管线的几项限制：任意命中与相交着色器里不能再发射光线；命中属性不超过 32 字节；光追管线不进管线缓存。
- OpenGL ES 与 EGL：Windows 程序经 ANGLE 在 D3D11 上使用 OpenGL ES。本驱动只提供桌面 OpenGL。
- 与 OpenGL 兼容包（GLOn12）并存时指定 OpenGL 驱动：系统的 `opengl32` 每个进程只加载一个 OpenGL 驱动，可能加载 GLOn12。
- 多个调度节点：Mali 固件已让多个任务组同时执行，拆成多个节点不增加并行。
- 原生栅栏，以及依赖它的用户态直接提交、D3D12 栅栏屏障第 2 级与 Vulkan 的 GPU 侧原生等待与信号：现在的 Windows（`dxgkrnl.sys` 10.0.26100.9444）在系统侧把原生栅栏特性固定为关，对所有显卡都不打开，驱动无法启用。Windows 11 26H2 的官方 ARM64 映像带的是同一个 `dxgkrnl.sys`。微软在稳定版系统中开放之后再实施。
- D3D12 的异步命令与栅栏屏障第 1 级：已公开的最新 WDK（10.0.28000.2526）还没有这两项的驱动入口，公开之后再实施。同样，着色器模型 6.9 要核心 DDI 0120，驱动报到 6.8；D3D12 视频的 QP 图（视频特性 41～43）也没有公开的驱动入口。
- WDDM 3.2 的分配驱逐与提升前通知、页式显存管理器：前者系统文档标为预发布，后者系统只给出特性号、没有公开规定，系统开放之后再实施。
- 系统自带 D3D12 运行时的限制：Windows 11 24H2 的 `D3D12Core.dll`（10.0.26100.9457）只启用视频特性版本 30，视频处理的查找表要应用按本地方式装载 Agility SDK 1.620.2 以上的运行时才能用，参考帧为空的 `DecodeFrame1` 被运行时拒绝；同一运行时不认紧凑对齐（特性 54）；`ShaderCacheControl` 只在开发者模式下生效。
- Windows 的几项约束：会话 0（服务）没有显示输出，D3D、Vulkan 与 OpenGL 程序都不能呈现画面（Vulkan 丢弃这一帧、仍返回 `VK_SUCCESS`；D3D9 的 `Direct3DCreate9Ex` 返回 `0x8876086A`）；系统打开硬件调度时键控互斥只能用旧式栅栏，Vulkan 因此不报 `VK_KHR_win32_keyed_mutex`；独占全屏的交换链不能用帧延迟等待对象；开发板上的 Vulkan 加载器 1.3.300 不列出 KHR 的表面维护扩展。

### 计算

- 自行编写的 Windows ML 执行提供程序：应用只从微软与硬件厂商的目录取得执行提供程序。DirectML 经本驱动的 D3D12 运行。大模型推理使用 llama.cpp 与 Ollama 的 Vulkan 后端。
- OpenCL 的 `cl_khr_subgroups`：这个扩展要求子组能独立前进，本项目的计算队列用同一条硬件队列，给不出这个保证，因此不报告；子组的着色器特性与 `cl_khr_subgroup_shuffle`、`cl_khr_subgroup_shuffle_relative` 正常报告。
- NPU 驱动：不在本项目范围。RK3588 的 NPU 要新的 ACPI 节点与单独的 MCDM 驱动，与 GPU 驱动无关。

### 性能

- 长计算派发拆分的开销：为避开系统的 2 秒超时，Vulkan 驱动把估时较长的计算派发拆成多次提交。`benchncnn` 35 个模型合计比不拆慢约 7%。设 `RK_VK_SPLIT=0` 可关掉拆分，但单个派发超过 2 秒时系统会复位 GPU。
- Godot 兼容模式（经 ANGLE 在 D3D11 上运行）约 20 帧/秒：`R10G10B10A2_UNORM` 的帧经 GDI 读回并缩位后显示，每帧约 17.5 ms，帧率受它限制。
- GPU 750 MHz 档：`benchncnn` 与 llama.cpp 逐字生成比 594 MHz 快约 25%，llama.cpp 批次 512 的提示词处理反而从 6.33 降到 5.96 t/s，原因未查明。
- 光线追踪第一次构建加速结构时编译 8 份基数排序管线，公共构建只用其中 4 份，第一次构建因此较慢；之后复用，不再编译。
- D3D12 回读堆的 CPU 读取走写合并映射：结果正确，读得慢。
- 多重采样渲染目标没有 AFBC 与 AFRC 带宽压缩，带宽高于单采样目标。

### HDMI 输入

- HDCP 加密的输入：不解密。需要 HDCP 许可与设备密钥，开源驱动无法提供。信号源对受保护内容输出黑屏或拒绝输出。
- 4K@120 与 8K 输入：接收控制器支持到 HDMI 2.0（TMDS 字符率 600 MHz），不支持 HDMI 2.1 FRL。
- HDMI-CEC：Windows 没有 CEC 的系统接口。
- 软件 HPD 脉冲与动态更换 EDID 变体（热拔插脉冲、720p/禁 YCbCr/无 CTA 扩展块，以及 44.1 kHz 音频采样率变体）的信号源重协商未在原生 HDMI 源上实测验证：硬件采样已确认驱动把物理 HPD 引脚拉低（实测至 2000 ms）、写入并校验 EDID 变体且不中断采集与录音，但测试所用的 Steam Deck 经 USB-C 转 HDMI 主动桥接转接线接入时，转接芯片不向上游转发下游 HPD 断开，这三项开发板判据（`replug`、`edid-matrix`、`audio-edid`）均因信号源未失锁按跳过处理。

### 电源

- 睡眠（S1～S3）与低电量待机：开发板固件是精简 ACPI，不支持，也没有电源引擎插件。因此睡眠唤醒后的显示与虚拟显示器恢复、系统下发的视频单元功耗状态（`VideoRtpm` 为 1 时的 F1）都无法测试。

### 虚拟化

- GPU 分区：分区要求 SR-IOV 虚拟设备与 IOMMU 隔离。Mali-G610 没有硬件虚拟化，GPU 不是 PCIe 设备，也不在系统 SMMU 后面，因此也搭不出安全虚拟机。来宾经 GPU 半虚拟化使用本 GPU。
- Hyper-V 来宾停止后再开机可能停在启动画面：强制关闭、正常关机、停设备之后都一样，开机期间本驱动没有被调用，停在系统的虚拟 PCI 设备打开流程。绕法：删掉虚拟机的 GPU 分区适配器开一次机，再加回适配器；`tools\virt\new-guest-vm.ps1 -Stage Recover` 自动做这几步。
- 来宾里的宿主驱动库目录是建盘时拷进去的：宿主换了驱动包之后，来宾里的 GPU 报错，要删掉虚拟机重做硬盘（`new-guest-vm.ps1` 的 `-Stage Remove`、`-Stage Disk -Recreate`、`-Stage Vm`）。
- WSL 中 Linux 来宾系统的窗口画面零拷贝：零拷贝要求来宾有 DRM 设备节点，WSL 不给来宾提供 `/dev/dri`，来宾的窗口表面只能经 CPU 拷贝。

### 签名与认证

- 正式签名：需要 EV 代码签名证书，并经微软合作伙伴中心提交。本项目使用测试签名。
- WHQL 认证：要求整机平台通过硬件认证测试（HLK）。本项目的 HLK 仅用于查找问题。HLK 里 OPM 的三项（没有厂商许可与证书）与 HVCI 就绪检查（开发板上基于虚拟化的安全没有运行）预期不过。
- 缺省设置的 Edge 经 WebGPU 的 D3D12 与 Vulkan 后端使用本 GPU：Edge 的 GPU 进程只装载微软签名的模块，测试签名的 D3D12 与 Vulkan 用户态驱动被拒，页面改用软件渲染。启动参数加 `--allow-third-party-modules` 时页面使用本 GPU。Chromium 的 WebGPU 厂商名单不含本 GPU，另须加 `--enable-unsafe-webgpu`。
- 缺省设置的 Edge 与 Chrome 的 WebRTC 与 `MediaRecorder` 使用硬件 H.264 编码：同一原因，浏览器的 GPU 进程拒装测试签名的硬件 MFT 与 D3D12 用户态驱动，退回软件编码器 OpenH264。关闭浏览器沙箱时 Chrome 与 Edge 均可使用硬件编码（本驱动对 D3D12 H.264 编码已缺省报告 1 个长期参考帧与 2 槽 DPB，Edge 的 D3D12 编码器路径仍有缺口）。
- 经 Media Foundation 的 Sink Writer 编码的程序交 D3D12 设备管理器时用不上本项目的硬件编码 MFT：Sink Writer 向设备查询 `IDXGIDevice` 以确定适配器，D3D12 设备不实现这个接口。Sink Writer 因此改用按优先级排序的第一个编码器。本项目的 MFT 没有优先级（优先级由微软分配，需要证书），排在软件编码器之后，开发板实测选中的是系统或商店的软件编码器。交 D3D11 设备管理器并打开硬件变换时，Sink Writer 选用本项目的 MFT。Edge 的 WebRTC 解码在第一帧带色彩空间、重新初始化解码器时退回 FFmpeg，是 Edge 自身的问题，与本驱动无关。

### 开发板

- 本项目开发板第一个 HDMI 口 +5V 的二极管开路：这是这一块开发板的硬件损坏，不是驱动的限制。HDMI 采集器 Linkr 接第一个口时热插拔一直为低，第一个口上要用 Linkr 换线、断开接收端 EDID 的几项测试因此没有运行。
- 手上只有两台显示器：目标 2 进出拓扑的一组（`dp-move`）要三台同时出图，没有运行；多平面完成上报的第 9 条要单独关掉第一个口的显示器，没有运行。
- 开发板的 Windows 11 IoT 企业版 LTSC（26100）系统缺少商店组件与相应许可：Edge 播放 HEVC 所需的商店扩展、"电影和电视"与 Game Bar 都没有，系统的 MPEG-2 解码 MFT 激活失败（`0xc004f011`）；使用这些组件的应用测试记为跳过。

## 开关

注册表 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下的 `REG_DWORD` 值。仅含计算功能的驱动变体，服务名为 `rk3588gpuc`。下表只列常用开关，全部开关（含各视频单元单独开关与诊断开关）见表末链接。

| 开关 | 作用 | 缺省值 |
|---|---|---|
| `HwSch` | 硬件加速 GPU 调度：1 报告支持，是否启用由系统设置决定。0 关闭 | 1 |
| `HwFlipQueue` | 硬件翻转队列。1 打开；另要求硬件加速 GPU 调度生效，发布的驱动包上系统不允许，见[已知限制](#已知限制) | 0 |
| `HwCounters` | Mali 硬件性能计数器。1 打开 | 0 |
| `GpuPv` | GPU 半虚拟化（Hyper-V 来宾与 WSL 2）。0 关闭 | 1 |
| `DeepColor` | 10 位输出。0 关闭 | 1 |
| `HdrCaps` | HDR10 输出。0 关闭 | 1 |
| `Vrr` | 可变刷新率：报告能力并配置 DP 链路。0 关闭 | 1 |
| `Mpo` | 多平面叠加。0 关闭 | 1 |
| `PostComp` | 声明虚拟模式并报告合成后缩放能力。1 打开 | 0 |
| `VideoRtpm` | 视频单元的运行时电源。2 由驱动管理，单元空闲 100 ms 后下电；1 报给系统决定；0 与 2 相同 | 2 |
| `GpuClockMHz` | GPU 频率上限（MHz），可设为 750 | 594 |
| `GpuDvfs` | 按负载调频。0 固定在 `GpuClockMHz` 选出的档 | 1 |
| `GpuThermalTripC` | 降频温度（°C），取 50～85 | 85 |
| `GpuRtpm` | GPU 的运行时电源。0 不做；1 报给系统决定；2 由驱动管理，空闲 200 ms 后断电、有新任务时重新上电 | 0 |

1. 以管理员身份设置开关。下例关闭 HDR10 输出：

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdrCaps /t REG_DWORD /d 0 /f
   ```

2. 重启 GPU 设备（或重启系统）。屏幕黑几秒后恢复：

   ```
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

全部开关见 [docs/kmd/diagnostics/registry/reference.md](docs/kmd/diagnostics/registry/reference.md)。内置虚拟显示器的开关在它自己的设备键下，见 [docs/virtual-display/README.md](docs/virtual-display/README.md)。

## 测试通过率

开发板上最近一次的测试结果。原始结果见各模块文档的 `testing.md`。

本项目目前仅有一块物理开发板，且兼有其它用途，运行真实测试的频率因此显著受限，无法保证每次发布更新都必然已经过完整回归测试。

| 测试 | 范围 | 结果 |
|---|---|---|
| Vulkan 一致性测试（VK-GL-CTS 1.4.4.2） | `vk-default` 每 3 条取 1 条，946,408 条 | 支持的用例通过率 99.93%（通过 326,566，失败与崩溃 238） |
| 同上，另一份抽样 | `vk-default` 每 3 条取 1 条，946,407 条 | 支持的用例通过率 98.97%（通过 307,710，失败 3,190） |
| 同上，第三份抽样 | `vk-default` 每 3 条取 1 条，946,407 条 | 支持的用例通过率 99.92%（通过 327,077，失败 269） |
| 同上，第二份抽样中此前没有运行的用例 | 56,767 条；补上后三份抽样合起来覆盖 `vk-default` 全量 | 支持的用例全部通过（通过 19,919，不支持 36,848） |
| 同上，计算组 | `dEQP-VK.compute.*`，60,773 条 | 通过 736，失败 0 |
| 同上，时间线信号量 | 5,752 条 | 通过 5,747，不支持 5 |
| 同上，几何着色器 | `dEQP-VK.geometry.*`，199 条 | 支持的用例全部通过（191 条） |
| 同上，曲面细分 | `dEQP-VK.tessellation.*`，1,103 条 | 支持的用例全部通过（839 条） |
| 同上，计算、查询池、渲染通道绘制、单体管线缓存、曲面细分、着色器对象二进制、裁剪、几何八组 | 95,916 条 | 通过 22,034，不支持 73,876，失败 0；曲面细分不变性一组的 6 条崩溃修正后，该组 192 条全部通过 |
| 同上，光线追踪 | `dEQP-VK.ray_tracing_pipeline.*` 与深递归组，2,736 条 | 通过 2,408（主组 2,374 + 深递归 34），质量警告 8，不支持 320，失败 0 |
| 同上，视频 | `dEQP-VK.video.*`，2,283 条 | 通过 385，不支持 1,898，失败 0 |
| OpenCL 一致性测试 | mesa 快速清单 60 组，1,449 个子测试 | 通过 1,135，失败 24，不支持 290 |
| 同上，快速清单前 35 组的再测 | 721 个子测试 | 通过 620，失败 79，崩溃 4，超时 1，不支持 17 |
| 同上，Math 组 | `test_bruteforce -w`，212 个子测试 | 全部通过 |
| 同上，快速清单之外的三组 | 19 个子测试 | 全部通过 |
| 同上，Conversions 组 | `test_conversions -w`，900 个子测试 | 全部通过 |
| 同上，此前没有结论的两组 | `clCopyImage 2Darrayto3D`（75 个子测试）、`Kernel 3D float` | 两组都通过（用时 1886 秒、9764 秒） |
| 同上，信号量组 | 27 个子测试 | 全部通过 |
| OpenCL 应用 | clinfo、clpeak、CLBlast | 6 项全部通过 |
| llama.cpp 算子测试 | `test-backend-ops`（Vulkan 对比 CPU，含 `FLASH_ATTN_EXT`） | 通过 20,539（常规 15,207 + `FLASH_ATTN_EXT` 5,332），不支持 4,388，失败 0 |
| WebGL 一致性测试 | WebGL 1.0.4，971 页 | 通过 962，失败 9（驱动一侧 5 页随后复测全部通过，余 4 页为浏览器一侧） |
| 同上，WebGL 2.0.1 的前半轮 | 1,487 页（全集 2,865 页） | 通过 1,445，失败 41，1 页停住 |
| D3D9 探针 | 14 个子命令，三个架构 | 每个架构 197 条全部通过 |
| D3D9 实际程序 | DXUT 示例 12 个与 ILSpy（各两个架构）、Unigine Tropics、Unigine Sanctuary、TrackMania | 全部通过 |
| D3D11 可选能力探针 | 22 项能力，三个架构 | 24 条全部通过 |
| D3D11 回归 | 七组，三个架构 | 全部通过 |
| D3D11 实际程序 | DirectX SDK 示例 14 个、Unigine 五个 | 示例 28 次运行、Unigine 5 个全部通过 |
| D3D12 外部测试集（vkd3d-proton） | `query` 一组，11 条 | 通过 9，崩溃 2（上游已知的两条） |
| 同上，光线追踪 | `vkd3d-rt` 与层级 1.2 OMM 探针 | `vkd3d-rt` 24/24 通过（不含 2 条上游已知项）；层级 1.2 OMM 9/9 全部通过 |
| 视频解码探针 | 测试程序直接提交 H.264、HEVC、VP9 与 AV1，ARM64 | PCM、H.264、HEVC、VP9 共 99 条与 AV1 48 条全部通过；H.264 一致性解码（含单色 4:0:0 与 High 10）1,081 条全部通过 |
| 视频编码探针 | 测试程序直接提交 H.264 与 HEVC 编码，ARM64 | H.264 41 条、HEVC 22 条全部通过；码率控制两种编码各 5 档通过 |
| 视频一致性码流 | 一包 12 段、一包 8 段，经 D3D11 与 D3D12 各运行一次 | 两种接口相同：12 段通过 10、不支持 2；8 段全部通过 |
| 同上，Argon 码流 | 15 段 | 通过 5，失败 8（AV1 已知偏差），不支持 2 |
| 开发板整套回归 | 关闭硬件调度 88 步；打开硬件调度 87 步（不测整卡复位） | 关闭时通过 87、失败 1；打开时通过 86、失败 1 |
| 压力测试 | 30 分钟 | 305 步全部通过 |
| HLK | 第 0 轮 5 项；第 1 轮已运行 14 项 | 第 0 轮通过 3、失败 2；第 1 轮通过 11、失败 3 |

尚无通过率：OpenGL 一致性测试整轮（GL CTS、piglit）、WebGPU 一致性测试、WebGL 2.0.1 的后半轮、D3D12 外部测试集的其余各组、HLK 第 2～4 轮。

上游测试与样例本身的缺陷不算本驱动的失败，各模块的 `testing.md` 逐条写明：vkd3d-proton 的 `test_rayquery_root_table`（违反 DXR 规范）与 `test_raytracing_acceleration_structure_validation` 的一处检查（运行时交给驱动的标志相同）、`query` 组两例跳过后漏了返回而崩溃、`dxvk_interop` 两例；OpenCL 一致性测试 `bufferreadwriterect` 的重叠预检（本地补丁修正）；DirectX 光线追踪样例的 `m_descriptorsAllocated` 未初始化；WebGL 1.0.4 里浏览器一侧的 4 页；Mesa 上游给 G610 的 Vulkan 基线（失败 3 条、不稳定 179 条）。

## 组件

| 文件 | 功能 | 源码 |
|---|---|---|
| `rk3588gpu.sys`、`rk3588gpu.inf` | GPU 内核驱动。管理显存、GPU 页表、任务调度、GPU 故障、视频单元与显示输出（两个 HDMI 口与 USB-C 的 DP 输出）。 | `driver/` |
| `mali_csffw.bin` | Mali 固件。GPU 内核驱动启动时加载。取自 Armbian 的 `/lib/firmware/arm/mali/arch10.8/`。 | `firmware/` |
| `rk3588gpu_umd.dll` | D3D 用户态驱动的转发 DLL。按程序架构转发给 ARM64 版或 x64 版。 | `umdfwd/` |
| `rk3588gpu_umd_arm64.dll`、`rk3588gpu_umd_x64.dll`、`rk3588gpu_umd_x86.dll` | D3D 用户态驱动。x86 版供经 WoW64 运行的 32 位程序使用。 | `rk3588gpu-mesa` |
| `rk3588gpu_umd12.dll`、`rk3588gpu_umd12_arm64.dll`、`rk3588gpu_umd12_x64.dll`、`rk3588gpu_umd12_x86.dll` | D3D12 用户态驱动。`rk3588gpu_umd12.dll` 是 ARM64X 垫片：ARM64 进程经它载入 ARM64 版，x64 进程经它载入 x64 版。32 位进程直接载入 x86 版。 | `rk3588gpu-mesa`、`umdfwd/` |
| `vulkan_panfrost.dll` | Vulkan 驱动。 | `rk3588gpu-mesa` |
| `libvulkan_panfrost.so`、`panfrost_icd.linux.aarch64.json` | WSL 中 Linux 来宾的 Vulkan 驱动。驱动包根目录的 `install-panvk-linux.ps1` 把它安装到来宾。 | `rk3588gpu-mesa` |
| `RusticlOpenCL.dll`、`RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll` | OpenCL 驱动。`RusticlOpenCL.dll` 是 ARM64X 转发 DLL：ARM64 进程经它载入 ARM64 版，x64 进程经它载入 x64 版。32 位进程直接载入 x86 版。 | `rk3588gpu-mesa` |
| `opengl32.dll`、`libgallium_wgl.dll` | OpenGL 库。把 OpenGL 调用转为 Vulkan 调用。系统自带的 `opengl32` 经驱动包 INF 的注册加载 `libgallium_wgl.dll`。`opengl32.dll` 放在程序目录时，仅该程序直接使用它。 | `rk3588gpu-mesa` |
| `rk3588gpu_mjpgdec.dll`、`rk3588gpu_mjpgdec_<架构>.dll` | 硬件 MJPEG 解码 MFT。`rk3588gpu_mjpgdec.dll` 是 ARM64X 垫片，三个架构各有一份实体。 | `mft/` |
| `rk3588idd.dll` | 虚拟显示器驱动。驱动包缺省包含，新建的设备缺省启用。常驻安装时用参数 `-VirtualMonitor` 启用或停用。生成驱动包时加 `-NoIdd` 则不包含。 | `idd/` |
| `rk3588hdmirx.sys`、`rk3588hdmirx.inf` | HDMI 输入采集驱动。把 HDMI 输入口收到的画面报告为视频采集设备。 | `hdmirx/` |
| `rk3588hdmirxaud.sys`、`rk3588hdmirxaud.inf` | HDMI 输入音频驱动。把 HDMI 输入里的声音报告为录音设备。 | `hdmirxaud/` |
| `ACPITABL.DAT` | 测试 ACPI 表。向 Windows 声明 GPU 设备、HDMI 输入设备与音频用的 I2S 节点。 | `acpi/` |

### 架构说明

- dwm 在 GPU 上合成桌面。GPU 内核驱动直接写显示控制器的扫描缓冲，经 HDMI 输出到显示器。
- Mali-G610 的渲染、显存、页表与显示输出由同一个 GPU 内核驱动 `rk3588gpu.sys` 管理。
- 旧显示路径已退役。HDMI 显示驱动 `rk3588disp` 不再随驱动包安装。虚拟显示器驱动不再读回与送帧，仅作内置虚拟显示器。旧显示路径的源码不在公开仓库中。
- 用户态驱动基于 mesa 26.0.8，改为使用 Windows 显卡驱动接口。完整源码维护在派生仓库 [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa)，构建前由 `mesa/fetch-mesa.ps1` 按 `mesa/mesa-source.txt` 拉取。
  - D3D 用户态驱动：mesa 的 D3D10 驱动前端与 Mali 图形驱动 panfrost。
  - D3D12 用户态驱动：本项目新写的 D3D12 前端，静态链接 PanVK；DXIL 经 dxil-spirv、DXBC 经 dxbc-spirv 翻成 SPIR-V。
  - Vulkan 驱动：Mali Vulkan 驱动 PanVK。
  - OpenCL 驱动：mesa 的 OpenCL 前端 rusticl 与 panfrost。
- D3D9 驱动接口与 D3D11 视频接口编译在 D3D 用户态驱动的同一个 DLL 中。GPU 内核驱动把视频单元作为视频引擎管理。
- 上表未列出的组件：
  - 视频编码的硬件 MFT `rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll`，用 mesa 上游的 Media Foundation 编码前端编出。生成驱动包时加 `-WithHmft` 才包含。
  - HDMI 与 USB-C DP 的音频播放使用社区的 Rockchip Windows 音频驱动（上游 [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers) 的 `rk3xi2sbus` 与 `csaudiork3x`；上游合并相关补丁前须使用维护者 fork 的 [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) 分支），不随驱动包发布。
  - HDMI 输入音频需要社区 `pl330dma` 驱动的外设请求号补丁（上游 [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers)；上游合并相关补丁前须使用维护者 fork 的 [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) 分支）。
  - USB-C 的 Type-C 连接器驱动 `rk3588usbc.sys`。单独构建，不随驱动包发布。
- 各模块的详细文档索引见 [docs/README.md](docs/README.md)。

## 目录结构

| 目录 | 内容 |
|---|---|
| `driver/` | GPU 内核驱动 |
| `common/` | GPU 内核驱动与外围驱动共用的纯头（不含内核头，包含方按相对路径引用） |
| `idd/` | 虚拟显示器驱动与安装脚本 |
| `hdmirx/` | HDMI 输入采集驱动 |
| `hdmirxaud/` | HDMI 输入音频驱动 |
| `usbc/` | USB-C 的 Type-C 连接器驱动 |
| `regpeek/` | 只读寄存器读取驱动，供诊断脚本 `regpeek.ps1` 使用 |
| `umdfwd/` | D3D 用户态驱动、D3D12 用户态驱动与 MFT 的转发 DLL |
| `mft/` | 硬件 MJPEG 解码 MFT |
| `mesa/` | mesa 构建脚本、交叉编译配置、预生成着色器、头文件替身、拉源码脚本（`fetch-mesa.ps1`、`mesa-source.txt`）与测试程序。mesa 源码不在本仓库中。 |
| `acpi/` | 测试 ACPI 表源码 |
| `firmware/` | Mali 固件 |
| `tools/` | 打包、安装、恢复、诊断与测试运行脚本；GPU 内核驱动测试工具；开发板脚本（`tools/board/`） |
| `test/` | GPU 内核驱动纯逻辑部分的单元测试 |
| `docs/` | 模块文档：按模块分目录，写各模块的现状、设计、接口、测试与排障 |
| `LICENSES/` | 第三方组件许可证正文 |

## 构建

### 准备工作

在 Windows x64 电脑上准备下表中的工具。版本与安装位置见[构建与打包的参考](docs/install/package/build/reference.md)的"环境前提"一节。

| 工具 | 用途 |
|---|---|
| Visual Studio 2022 生成工具，含"C++ Clang Compiler for Windows"组件（clang-cl 19） | 编译驱动与 mesa |
| Windows SDK 与 WDK 10.0.26100（WDK 为 NuGet 包，放在 NuGet 包根）；D3D12 用户态驱动另用同一目录里 10.0.28000.2526 的 SDK 与 WDK 包 | 编译驱动、D3D 用户态驱动与 D3D12 用户态驱动 |
| DirectX 12 Agility SDK 1.620.2 NuGet 包（`microsoft.direct3d.d3d12.1.620.2.nupkg`，放在外部源码根的 `ms-agility-sdk\`） | 打包 `d3d12probe-agility.exe` 所需的 `D3D12Core.dll` 与许可条款 |
| D3D12 翻译库 dxil-spirv 与 dxbc-spirv 的 git 仓库（放在外部源码根的 `dxil-spirv\`、`dxbc-spirv\`） | 构建 D3D12 用户态驱动 |
| zlib 1.3.1 源码包与 meson 补丁（放在外部源码根的 `zlib-wrap\`） | mesa 的磁盘着色器缓存 |
| Vulkan SDK 1.4.363.0（安装器设置环境变量 `VULKAN_SDK`，并把 `glslangValidator` 所在目录加进 `PATH`） | 构建 Vulkan 驱动；D3D12 翻译库用它的 SPIR-V 头 |
| Python 3，以及 meson、ninja、Mako、PyYAML、packaging | 构建 mesa |
| winflexbison（`C:\winflexbison`） | 构建 OpenGL 库、D3D 用户态驱动与 OpenCL 驱动 |
| Rust 工具链（含 `aarch64-pc-windows-msvc` 与 `i686-pc-windows-msvc` 目标）与 `bindgen`，位于 `%CARGO_HOME%\bin`（缺省 `%USERPROFILE%\.cargo\bin`） | 构建 OpenCL 驱动（rusticl） |
| OpenCL 工具链：LLVM 20.1.8、libclc、SPIRV-LLVM-Translator、SPIRV-Tools（放在工具链根的 `opencl-toolchain\`） | 构建 OpenCL 驱动 |
| `sccache`（可选；缓存目录由环境变量 `SCCACHE_DIR` 指定，未设置时使用 `%LOCALAPPDATA%\rk3588gpu\sccache`；未安装时不使用） | 加速 mesa 编译 |
| WSL Ubuntu-24.04 中的 iasl | 编译测试 ACPI 表 |
| 测试证书 `CN=ROCK5T local driver test`，位于 `Cert:\CurrentUser\My`（运行 `tools\new-test-cert.ps1` 生成）；发布版驱动包（`-Release`）改用 `CN=rk3588gpu-win release test`（运行 `tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'` 生成） | 为驱动包签名 |

仓库外的依赖放在下表的三个根目录。未设置环境变量时，取与本仓库同级的目录。各项的来源、版本与目录结构见同一参考的"外部依赖清单"。

| 环境变量 | 根目录 | 未设置时 |
|---|---|---|
| `RK3588GPU_EXT_SRC` | 外部源码根 | `..\ext-src\` |
| `RK3588GPU_TOOLS_DL` | 工具链根 | `..\tools-dl\` |
| `RK3588GPU_NUGET_ROOT` | NuGet 包根 | `..\if_re\packages\` |

mesa 源码不在本仓库中，维护在派生仓库 [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa)。构建前运行 `pwsh -NoProfile -File mesa\fetch-mesa.ps1`，脚本按 `mesa/mesa-source.txt` 中的仓库地址与提交号拉取源码到 `mesa\src\mesa-26.0.8`。

开发板运行时的外部前置（独立于本仓库驱动包）：

- **UEFI 固件**：上游 [edk2-porting/edk2-rk3588](https://github.com/edk2-porting/edk2-rk3588)。相关 PR 合并前，ROCK 5T 须使用维护者 fork 的 [`rock5t-gpu-win`](https://github.com/Meari-Prototype/edk2-rk3588/tree/rock5t-gpu-win) 分支自行构建：它是 `rock5t`（[#293](https://github.com/edk2-porting/edk2-rk3588/pull/293)）与 [#292](https://github.com/edk2-porting/edk2-rk3588/pull/292) 内存映射、[#291](https://github.com/edk2-porting/edk2-rk3588/pull/291) I2S0 MCLK、[#295](https://github.com/edk2-porting/edk2-rk3588/pull/295) 温控与 ROCK 5T 温控启用、FUSB302、RK806 关机断电的合并（编号均为 edk2-porting/edk2-rk3588 的 PR）。风扇在 4 ms 周期下低档不转，见 issue [#294](https://github.com/edk2-porting/edk2-rk3588/issues/294)。
- **社区驱动补丁**：上游 [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers)。补丁合并前须使用维护者 fork 的 [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) 分支自行构建：它在上游 master 上合并了 `csaudiork3x` 的 HDMI 插孔（[#64](https://github.com/worproject/Rockchip-Windows-Drivers/pull/64)）、DP0 音频（SPDIF_TX2，[#65](https://github.com/worproject/Rockchip-Windows-Drivers/pull/65)）、`pl330dma` 的外设请求号（[#66](https://github.com/worproject/Rockchip-Windows-Drivers/pull/66)）、`rk3xi2c` 的 DPC 修复（[#67](https://github.com/worproject/Rockchip-Windows-Drivers/pull/67)）与 `rk3588tsadc`（[#63](https://github.com/worproject/Rockchip-Windows-Drivers/pull/63)），括号里是各项单独提交给 worproject/Rockchip-Windows-Drivers 的 PR。HDMI / DP 音频用其中的 `rk3xi2sbus` 与 `csaudiork3x`，HDMI 输入音频用 `pl330dma`，温控用 `rk3588tsadc`。

### 步骤

完整命令与参数见[构建与打包](docs/install/package/build/README.md)。

1. 拉取 mesa 源码到 `mesa\src\mesa-26.0.8`：`pwsh -NoProfile -File mesa\fetch-mesa.ps1`（按 `mesa\mesa-source.txt` 拉取）。
2. 准备 mesa 源码树的子项目。构建不下载子项目。
   - DirectX-Headers：`git clone --depth 1 --branch v1.618.1 https://github.com/microsoft/DirectX-Headers.git mesa\src\mesa-26.0.8\subprojects\DirectX-Headers-1.0`。
   - D3D12 翻译库：`pwsh -NoProfile -File mesa\tools\d3d12-subprojects.ps1 -Src mesa\src\mesa-26.0.8`。脚本从外部源码根复制 dxil-spirv 与 dxbc-spirv，从 Vulkan SDK 复制 SPIR-V 头，再打上本项目的补丁；末行为 `subprojects ok`。
3. 生成测试签名证书（本机尚未生成时）：`pwsh -NoProfile -File tools\new-test-cert.ps1`。构建发布版驱动包时另生成发布用的测试证书：`pwsh -NoProfile -File tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'`。
4. 构建三个架构的 Vulkan 驱动与 OpenGL 库：`mesa\build.ps1` 与 `mesa\build.ps1 -Gl`，`-Arch arm64`、`-Arch x64` 与 `-Arch x86` 各运行一次。
5. 打包：`mesa\package.ps1 -WithGl -WithX64 -WithX86`。
6. 构建三个架构的 D3D 用户态驱动：`mesa\x4-panfrost.ps1 -D3d10umd -Src mesa\src\mesa-26.0.8`，`-Arch arm64`、`-Arch x64` 与 `-Arch x86` 各运行一次。
7. 构建三个架构的 D3D12 用户态驱动：`mesa\build.ps1 -D3d12`，`-Arch arm64`、`-Arch x64` 与 `-Arch x86` 各运行一次。
8. 构建三个架构的 OpenCL 驱动：`mesa\build-opencl.ps1`，`-Arch arm64`、`-Arch x64 -Gallium panfrost` 与 `-Arch x86` 各运行一次。
9. 构建三个架构的测试程序：`mesa\tests\build-tests.ps1 -Arch arm64`，`-Arch x64` 与 `-Arch x86` 各运行一次。
10. 打 OpenCL 包：`mesa\package-opencl.ps1`。它取第 8 步的三份驱动与第 9 步的 `clprobe`。
11. 生成驱动包：`tools\build.ps1`（构建发布版驱动包时加 `-Release`）。

    结果：驱动包生成在 `out\<时间戳>\`。

> 注意：构建 D3D 用户态驱动用的源码树就是 `mesa\fetch-mesa.ps1` 拉取的 `mesa\src\mesa-26.0.8`，也是 `x4-panfrost.ps1` 的 `-Src` 缺省值；换了源码树位置时用 `-Src` 指过去。

> 注意：第 5 步须同时带 `-WithGl`、`-WithX64`、`-WithX86`。缺少任一个时，第 11 步失败。

> 注意：构建发布版驱动包时，第 4、6、7、8 步的 mesa 脚本也加 `-Release`。

## 安装

在开发板上以管理员身份操作。

1. 启用测试模式：

   ```
   bcdedit /set testsigning on
   ```

2. 重启开发板。
3. 取得驱动包：从 [GitHub Releases](https://github.com/Meari-Prototype/rk3588gpu-win/releases) 下载发布版，或按[构建](#构建)一节自行生成；把驱动包复制到开发板。
4. 首次安装时，先放入测试 ACPI 表并装入内核驱动；升级与回退时跳过这一步。

   ```
   pwsh -File <驱动包>\install-gpu.ps1
   ```

   输出末行是 `RESULT: OK`，并打印 `REBOOT REQUIRED`。重启开发板进入 Windows，设备管理器中出现 `RK3588 GPU`。

5. 运行安装脚本：

   ```
   pwsh -File <驱动包>\install-resident.ps1
   ```

   首次安装、升级与回退都使用此命令。

6. 查看输出末行：
   - `RESULT: OK`：安装完成。
   - `RESULT: REBOOT PENDING (exit 3010)`：重启开发板，再运行一次第 5 步。

详细说明见 [docs/install/setup/README.md](docs/install/setup/README.md) 与 [tools/README.md](tools/README.md) 第 3.1 节。

> 注意：需要改变多台显示器的排列时，按安装脚本输出的提示，在桌面会话中设置一次显示拓扑。

## 恢复

| 现象 | 操作 |
|---|---|
| 安装后桌面异常 | 运行 `pwsh -File <驱动包>\resident-recover.ps1 -Mode umd-off`。D3D 用户态驱动停用，桌面改由 WARP 渲染；已安装的虚拟显示器驱动一并停用。其他模式见 [tools/README.md](tools/README.md)。 |
| 重启 GPU 设备或整卡复位后，桌面整屏深灰、没有任务栏，资源管理器仍在运行 | 在桌面会话中重新启动 `explorer.exe`。原因未确认。 |
| 原地升级后，显示器整屏黑、桌面停止刷新，dwm 仍在运行 | 以管理员身份运行 `taskkill /f /im dwm.exe`。系统自动重新启动 dwm，桌面恢复。 |
| 原地升级期间，正在运行的 D3D 程序停止响应 | 结束该程序，重新打开。 |

## 文档

> 警告：编写或运行任何在屏幕上显示画面的测试之前，阅读 [docs/testing/display-safety.md](docs/testing/display-safety.md)。测试画面禁止闪烁：闪烁画面可能诱发光敏性癫痫。

为尽可能保障不使用人工智能代理的开发者也在事实上有能力参与到本项目的开发中，本项目保留了相对完整的文档与注释体系。因此，文档相对代码将不可避免地具有滞后性。

| 文档 | 内容 |
|---|---|
| [docs/README.md](docs/README.md) | 模块文档总入口：各模块的现状、设计、接口、测试与排障；系统显示内核与硬件的事实 |
| [docs/testing/display-safety.md](docs/testing/display-safety.md) | 显示测试的安全规则：测试画面禁止闪烁，判定标准与允许的画面 |
| [CONTRIBUTING.md](CONTRIBUTING.md) | 贡献指南（英文版见 [CONTRIBUTING.en.md](CONTRIBUTING.en.md)）：开发与合并政策、验证方法与文档约定 |
| [SECURITY.md](SECURITY.md) | 安全策略与私密漏洞报告渠道（英文版见 [SECURITY.en.md](SECURITY.en.md)） |
| [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) | 第三方组件、权利人与许可证清单（英文版见 [THIRD-PARTY-NOTICES.en.md](THIRD-PARTY-NOTICES.en.md)） |
| [CHANGELOG.md](CHANGELOG.md) | 版本更新日志（英文版见 [CHANGELOG.en.md](CHANGELOG.en.md)） |
| [driver/README.md](driver/README.md) | GPU 内核驱动 |
| [idd/README.md](idd/README.md) | 虚拟显示器驱动 |
| [umdfwd/README.md](umdfwd/README.md) | D3D 用户态驱动的转发 DLL |
| [mft/README.md](mft/README.md) | 硬件 MJPEG 解码 MFT |
| [mesa/README.md](mesa/README.md) | mesa 源码拉取、构建脚本与测试程序 |
| [tools/README.md](tools/README.md) | 打包、安装、恢复与测试工具 |

## 开发与贡献

- 本项目的本地开发进度可能领先于公开仓库的发布版本，公开仓库按版本同步更新。
- 遇到缺陷、兼容性问题或需要新功能时，请尽量在 [GitHub Issues](https://github.com/Meari-Prototype/rk3588gpu-win/issues) 提交 issue；一般使用与技术交流可使用 [GitHub Discussions](https://github.com/Meari-Prototype/rk3588gpu-win/discussions)。
- 外部提交的 PR 可能不会原样合入而被拒绝，改为由作者整合成与开发主线兼容的版本。
- 对于作者没有的硬件设备，相关 PR 将保持打开，待作者取得对应设备并完成端到端验证后，再考虑合入主线。

改动验证方法、文档约定、测试画面安全规则与提交要求见 [CONTRIBUTING.md](CONTRIBUTING.md)（英文版见 [CONTRIBUTING.en.md](CONTRIBUTING.en.md)）。安全问题请勿提交公开 issue，请按 [SECURITY.md](SECURITY.md) 报告。

## 支持本项目

欢迎通过 [GitHub Sponsors](https://github.com/sponsors/Meari-Prototype) 赞助本项目。赞助款项用于购买测试设备，以补齐因缺少对应硬件而无法验证或实现的功能。

当前缺少的测试设备清单：

- **声明 Adaptive-Sync 的 DisplayPort 显示器**（EDID 1.4、声明连续频率且 DPCD 声明 Adaptive-Sync）：用于实际验证 USB-C DisplayPort 输出的可变刷新率（VRR）。
- **链路上限低于 594 MHz 的 HDMI 显示器**：用于验证 TMDS 链路上限过滤，以及 4K@60 等模式下的 YCbCr 4:2:0 输出路径。
- **eDP 或 MIPI-DSI 内置面板**：用于实现与验证内置面板输出及背光亮度控制。
- **可接入开发板的实体相机**（如 USB UVC 相机）：用于实现与验证系统拍照流程对硬件 JPEG 编码的调用。
- **其它 RK3588 开发板**：用于在 Radxa ROCK 5T 之外验证不同板型的兼容性与板级适配。
- **第二块 Radxa ROCK 5T 开发板**：用于专职承担完整回归测试，并补测当前开发板因第一个 HDMI 口 +5V 二极管开路而无法运行的热插拔与 EDID 断开测试。

如有意捐赠或出借上述测试设备，请经 GitHub 私信联系维护者（`@Meari-Prototype`）；维护者不公开个人住址。

## 许可证

本项目原创的代码与文档按 MIT 许可证发布，全文见仓库根目录的 [LICENSE](LICENSE)。

本项目秉承“将计算资源平等且廉价地惠及给每一个人”的思想理念，选用 MIT 许可证系刻意为之，意在方便学习、改写、重构或商用等目的。

仓库内代码不追求从零完整重写，主要考量包括：
- 大幅减少仅基于回避许可证的无意义重复实现劳动。
- 基于硬件事实而不可避免的，最终结果一致的实现。
- 尽可能兼容于现有设施，方便社区参与未来维护。

仓库与驱动包里还有第三方的代码、数据与二进制，它们按各自的许可证发布：完整清单（组件、权利人、所在文件、取用方式）见 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)，许可证正文在 `LICENSES/`。驱动包根目录带 `LICENSE`、`THIRD-PARTY-NOTICES.md`、它的英文版 `THIRD-PARTY-NOTICES.en.md` 与 `LICENSES/` 的副本。主要类别：

- 按 MIT 使用：Mesa；Linux panthor 驱动（上游 `GPL-2.0 or MIT`）；Linux DRM 的 EDID 与 ELD 代码；virtio-win-mesa 与 Gallium Nine 的 D3D9 代码；瑞芯微 MPP 中 `Apache-2.0 OR MIT` 双许可的表；静态链接的 dxil-spirv 与 dxbc-spirv（D3D12 用户态驱动）、DirectX-Headers（用户态驱动）与 Rust 标准库（OpenCL 驱动，上游 `MIT OR Apache-2.0`）。
- BSD-2-Clause-Patent：从 EDK2-rockchip 移植的显示代码，文件头标 `MIT AND BSD-2-Clause-Patent` 并保留原权利人。
- BSD-2-Clause 与 AOM 专利许可：AV1 默认 CDF 表；编进用户态驱动的 Mesa xxHash 只按 BSD-2-Clause，与 AOM 专利许可无关。
- BSD-3-Clause：libvpx 的 VP9 概率表（另有 libvpx 的专利授权）、HEVC 参考软件 HM 的 CABAC 初始化表；编进用户态驱动的 Mesa Berkeley SoftFloat 与 Vulkan 运行时的 radix sort；随 dxil-spirv 静态链接的 glslang `SpvBuilder`。
- Apache-2.0：Khronos 的 API 头文件、瑞芯微 MPP 中仅 Apache-2.0 许可的编码表（文件头写明经本项目修改）、补丁版的社区驱动 `pl330dma` 与 `rk3xi2c`、静态链接进 OpenCL 驱动的 SPIRV-Tools。
- Apache-2.0 WITH LLVM-exception 与 NCSA：静态链接进 OpenCL 驱动的 LLVM 20.1.8 与 Clang、libclc、SPIRV-LLVM-Translator。
- BSL-1.0：Mesa 的 C11 线程实现。
- Zlib：静态链接进用户态驱动的 zlib 1.3.1，压缩磁盘着色器缓存。
- LGPL-2.1-or-later：移植自 vkd3d-proton 的采样器反馈着色器，编进 D3D12 用户态驱动。
- MS-PL：虚拟显示器驱动 `idd/rk3588idd.cpp`、`idd/rk3588idd.inf`，派生自微软的 IddSampleDriver。
- 非开源许可：Mali 固件 `firmware/mali_csffw.bin` 按 Arm 的最终用户许可分发；驱动包里给 `d3d12probe-agility.exe` 用的 `D3D12Core.dll` 按微软 Agility SDK 的许可条款分发，条款随 DLL 放在同一目录。

D3D12 用户态驱动因此含 LGPL-2.1-or-later 成分（移植自 vkd3d-proton 的着色器）：对应源码（含本项目的改动与生成脚本）在派生仓库 [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa) 公开，驱动包随附 `THIRD-PARTY-NOTICES.md` 与 `LICENSES/`。

以上内容已至少经过三轮完整对抗性全仓许可审查来尽可能保证合规。如仍有遗漏，请通过 [GitHub Issues](https://github.com/Meari-Prototype/rk3588gpu-win/issues) 告知；涉及敏感或安全问题时，请按 [SECURITY.md](SECURITY.md) 通过私密漏洞报告提交。

## 致谢

### 隆重致谢

- **DeepSeek-V4.1-Flash**：构筑了本仓库 70% 以上的代码。
- **ZCode 的 GLM 5.3 Flash**：每日3亿免费额度。

### 参与本仓库构筑的模型

- DeepSeek-V4.1-Flash / V4.1-Flash-1017 / V4.1-Flash-1214
- GLM 5.3 / 5.3 Flash / 5.4
- Claude Opus 5.5 / Haiku 5.5 / Sonnet 5.5 / Fable 5.1 / Mythos 5.1 / Mythos 5.2
- GPT-5.6 Luna / 6 Luna / 6.1 Sol / 6.2 Sol / 6.2 Astra / 6.3 Astra
- Kimi K3 / K3.1 Pro / K2.8 Preview
- Gemini 3.8 Flash / 4 Neon / 4 Carbon / 4 Argon / 4 Hydrogen / 4 Helium
- Grok 4.6 / 4.7
- Hy 4
- Qwen 3.8 Flash / 3.8 Flash-Next / 3.8 Max / 4-Max-Preview
- Sonus
- MiniMax 3.1 Flash
- MiMo V2.6 Flash
- SWE-2 / 2.1
- Muse Spark 1.3

### 为本仓库提供过额度的 harness 与供应商

- ZCode
- Claude Code
- OpenCode
- Command Code
- Open Design
- Codex
- Cursor / Grok Build
- Devin app
- WorkBuddy
- WorkBuddy AI
- Antigravity
- Kimi Code
- MiniMax Code
- Qoder
- Qoder CN
- DeepSeek harness
- GitHub Copilot
- Zed
- Mistral / Vibe Code
- Strata
- 千问办公
- 豆包工作
