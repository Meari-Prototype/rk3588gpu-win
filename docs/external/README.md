# 外部组件

本目录记录本项目用到、但不由本项目实现的组件的事实：硬件、Windows 组件和第三方程序的行为。

- 文档号：`EXT`。
- 读者：使用、排障或参与开发 `rk3588gpu-win` 的开发者。
- 本目录按硬件芯片、系统内核组件与第三方软件分目录记录外部事实。
- 只属于一个模块的外部事实写在那个模块的 `platform.md`；几个模块共用的写在这里，模块文档链接过来。

| 组件 | 写什么 |
|---|---|
| [程序与 dwm](apps-dwm/README.md) | 系统 opengl32 怎样选 OpenGL ICD，dxgkrnl 怎样回答 OpenGL 用户态驱动的查询，不同架构的进程读哪套注册值 |
| [桌面窗口管理器 dwm](dwm/README.md) | 合成引擎怎样把应用缓冲提升为直接翻转（独立翻转）：候选到转变的判定链、事件与拒绝原因、驱动侧的参与与未隔离的变量 |
| [D3D 运行时](d3d-runtime/README.md) | D3D 运行时对用户态驱动的要求：分配日志（ETW）、显存让出与收回、建对象错误码、格式校验，绘制与呈现的 DDI 约定 |
| [dxgkrnl](dxgkrnl/README.md) | 系统显示内核（dxgkrnl、dxgmms2）对内核驱动的要求，包括文档没写、反汇编查明的规则 |
| [Mali-G610 与固件](mali-g610/README.md) | GPU 寄存器、CSF 固件接口、GPU 页表格式、故障编码、实测值 |
| [CPU 与 GPU 之间的一致性](cpu-gpu-coherency.md) | CPU 写入对 Mali-G610 的可见性、RK3588 的 IO 一致性、WDDM 与 VidMm 的规则、ARM64 屏障规则，以及 Linux panthor 与 mesa 的做法 |
| [Vulkan 加载器与 ICD](vulkan-loader/README.md) | 加载器怎样找 ICD、接口 v7 的按适配器枚举、zink 对加载器的用法 |
| [显示控制器 VOP2 与 HDMI](vop2-hdmi/README.md) | VOP2 寄存器与时序、HDMI 控制器与 PHY、读取后会导致停止响应的寄存器 |
| [RK3588 视频单元](rk3588-video/README.md) | 视频解码器与编码器、电源域、IOMMU，Linux 驱动与许可证，D3D11 视频与 Media Foundation 的接口，格式专利 |
| [Rockchip Windows 社区驱动与固件 ACPI](rockchip-windows-drivers/README.md) | 社区的 Rockchip Windows 驱动与 edk2-rk3588 固件：版本、各驱动的职责、I2S 节点与 DMA 的 ACPI 约定、许可证、复用与回馈上游的途径 |
| [FUSB302 Type-C 端口控制器](fusb302/README.md) | FUSB302 的寄存器、CC 检测、PD 收发与中断，Linux 与 UEFI 固件两份驱动的做法 |
| [Type-C、PD 与 DisplayPort 交替模式](typec-pd/README.md) | DP 交替模式的消息顺序、状态与配置字段、引脚分配、热插拔与 IRQ_HPD 的传递 |
| [RK3588 USB 与 DP 组合 PHY](rk3588-usbdp-phy/README.md) | 组合 PHY 的地址、GRF 与复位、通道对应、初始化序列、DP 速率与摆幅、HPD 模拟位、UEFI 固件交给系统时的状态 |
| [DesignWare DP 发送控制器](dw-dp/README.md) | RK3588 DP 控制器的地址、时钟与复位、寄存器、AUX、热插拔、链路训练、视频参数，与 VOP2 视频端口的连接 |
| [Windows Type-C 连接器框架](windows-typec/README.md) | 驱动模型的选择、UcmTcpciCx 对客户端驱动的要求、交替模式的通知、ACPI 能力表、USB 双角色 |
| [RK3588 HDMI 接收控制器](rk3588-hdmirx/README.md) | 接收控制器的地址、中断、时钟与复位、帧 DMA、EDID、信号检测，Linux 两份驱动的序列 |
| [Windows 视频采集与录音设备的接口](windows-capture/README.md) | AVStream 小端口驱动的结构与 DMA、设备接口类别与 INF、相机应用与媒体类型、OBS 的用法、录音端点的三种途径 |
| [外部资料根 ext-src](ext-src.md) | 第三方资料的索引：每个目录放什么、从哪来、哪个版本、怎么重新取 |
