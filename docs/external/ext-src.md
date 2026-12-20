# 外部资料根 ext-src

驱动文档里的 `[参考: ext-src/<目录>/<文件>:<行>]` 标签指向第三方资料的本地副本。本文是这些目录的索引：每个目录放的是什么、从哪来、哪个版本、怎么重新取。标签本身不是仓库内的链接，`ext-src` 也不在公开仓库里。

- 文档号：`EXT-SRC`。
- 读者：想构建、测试或修改 `rk3588gpu-win` 的人。
- 本文只记事实：目录内容、来源 URL、提交或 tag、版本。查不到来源的写"未知"，不作推测。

## 1. 约定

- `ext-src` 是第三方资料的本地副本：微软与 Khronos 的文档和头文件、Linux 与瑞芯微的内核源码、编解码规范与码流、测试套件等。它不进仓库，也不随驱动分发。
- 定位方式：环境变量 `RK3588GPU_EXT_SRC` 给出 `ext-src` 的根目录；没有设置时用仓库相邻目录 `..\ext-src`，即与仓库目录同级。构建、测试与探针脚本都按这个约定求值，只用到其中少数几个目录时也可以单独设这个变量。
- 代码与文档用 `ext-src/<目录>/<文件>` 的相对路径引用资料的根，例如 `ext-src/rk3588-trm/text/part2-ch07-vop.txt`。
- 大多数目录带一份 `SOURCE.md` 或 `SOURCE.txt`，记录取回日期、URL、提交或 tag、许可，以及各文件的字节数与 SHA-256。少数目录是完整的 git 检出，提交号可用 `git -C ext-src/<目录> rev-parse HEAD` 现查。
- 有 28 个目录既没有 `.git` 也没有 `SOURCE`：资料是手工拷入的单个页面、PDF 或源文件，来源与版本无从查证。表里这些行的来源写"未知"，原因见第 10 节。

## 2. 表怎么读

- 目录名即 `ext-src` 下的子目录名。共 192 个，按资料类别分节，每节一张表。
- "内容"一列说这个目录里有哪些文件、用来查什么。"来源与版本"一列给仓库或下载地址、提交号、tag 或版本号；提交号写前 12 位。
- 同一个仓库被拆成几个目录时（例如 `torvalds/linux` 按子系统拆成十几个），每个目录只放该项目用到的那部分文件，来源列给的是该目录取材的那个提交。
- 许可按各目录 `SOURCE.md` 里记的为准：内核源码多为 GPL-2.0，微软文档多为 CC-BY-4.0，微软代码仓库多为 MIT。这些资料只作只读参照，不抄进本仓库。

## 3. 微软文档、头文件与官方示例（88 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `DirectX-Specs` | DirectX 各特性的工程规范：D3D12 视频编解码与处理、增强屏障、渲染通道、紧致放置资源、着色器编译插件 | `microsoft/DirectX-Specs`，提交 `9c2586441fa2` |
| `DirectXShaderCompiler-docs` | DXC 源码树的 `docs/`：DXIL 的生成与校验规则 | `microsoft/DirectXShaderCompiler`，提交 `49fea47e722b` |
| `DirectXShaderCompiler.wiki` | DXC 的 wiki：着色器模型 6.1/6.2/6.4、Wave 内建函数 | `microsoft/DirectXShaderCompiler.wiki`，提交 `c9884a439f5a` |
| `D3D11On12` | 微软 D3D11On12 的源码：资源、视频设备与命令翻译 | `microsoft/D3D11On12`，提交 `c6b5a961ee5e` |
| `D3D12TranslationLayer` | D3D11On12 等共用的 D3D12 翻译层源码 | `microsoft/D3D12TranslationLayer`，提交 `4b9c8f8a49c9` |
| `d3d11-functional-spec` | D3D11.3 功能规范（HTML，含平铺资源、格式支持等章节） | 未知 |
| `graphics-driver-samples` | 微软图形驱动示例：compute-only（CosUmd12）与 render-only（RosUmd）用户态驱动 | `microsoft/graphics-driver-samples`，提交 `de4a2161991e` |
| `ms-agility-sdk` | D3D12 Agility SDK 的 NuGet 包，含 D3D12Core 与 D3D12 头文件 | NuGet 包 `Microsoft.Direct3D.D3D12`；版本未记录 |
| `ms-classic-samples-mft-grayscale` | Windows-classic-samples 的灰度 MFT 示例（Media Foundation 变换） | `microsoft/Windows-classic-samples`，分支 `main`，提交 `434f6002bdf9` |
| `ms-d3d12core-board` | 开发板上的 `D3D12Core.dll`（ARM64X）与它的公开符号 | 取自开发板的 `System32`，符号来自 `msdl.microsoft.com`；版本 26100 |
| `ms-d3d9on12` | 微软 D3D9On12 的源码：适配器、DDI 桩、交换链 | `microsoft/D3D9On12`，提交 `8edda2de8a21` |
| `ms-ddi-deallocate` | `Deallocate2` 与 `DestroyAllocation2` 的 DDI 页（d3dumddi、d3dkmthk、d3dukmdt） | `MicrosoftDocs/windows-driver-docs-ddi`，分支 `staging` |
| `ms-ddi-d3d9-getcaps-win8` | D3D9 与 Windows 8 的 `GetCaps` 相关 DDI 页 | `MicrosoftDocs/windows-driver-docs-ddi` 分支 `staging`、`MicrosoftDocs/sdk-api` 分支 `docs` |
| `ms-ddi-d3d9-mpo-opt` | D3D9 多点覆盖（MPO）与优化相关页，含 `IDirect3DDevice9Ex::ComposeRects` | `MicrosoftDocs/windows-driver-docs-ddi`、`MicrosoftDocs/sdk-api`、`MicrosoftDocs/win32` 三个仓库 |
| `ms-ddi-d3dumddi-content-protection` | D3D 用户态驱动的内容保护 DDI：加密会话、加解密块、认证通道 | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-ddi-gpuva-evict` | 释放 GPU 虚拟地址与驱逐（Evict）的 DDI 页 | `MicrosoftDocs/windows-driver-docs-ddi`，分支 `staging` |
| `ms-ddi-iddcx-monitor` | IddCx 显示器对象的创建、到达与离开 | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-ddi-kmd-diag-wddm3` | WDDM 3 的内核诊断转义页（`D3DDDI_DRIVERESCAPE` 的 CPU 事件用量） | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-ddi-markers-umdlog` | 用户态驱动的标记与日志 DDI：`SetMarkerMode`、`LogUMDMarker` | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-ddi-mmprobeandlockpages` | `MmProbeAndLockPages` 的说明页 | `MicrosoftDocs/windows-driver-docs-ddi`，分支 `staging` |
| `ms-ddi-pofx-setpowerstate` | 电源框架与 `DxgkDdiSetPowerState`：组件级电源管理、激活组件 | `MicrosoftDocs/windows-driver-docs` 与 `MicrosoftDocs/windows-driver-docs-ddi` |
| `ms-ddi-shadercache-unused` | 着色器缓存相关的若干 DDI 页（本项目未采用其中的做法） | 未知 |
| `ms-ddi-updategpuva` | `UpdateGpuVirtualAddress` 及其回调、操作结构 | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-ddi-vrr-pdur` | 可变刷新率（周期帧通知）相关的 KMD、DXGI 与 UMD 页 | `MicrosoftDocs/windows-driver-docs-ddi` 分支 `staging`、`MicrosoftDocs/sdk-api` 分支 `docs` |
| `ms-ddi-wdfinterrupt-disable` | `WdfInterruptDisable` 与中断工作项的调用约束 | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-ddi-wdm-workitem` | `IoInitializeWorkItem` 等 WDM 工作项例程 | `MicrosoftDocs/windows-driver-docs-ddi`，分支 `staging` |
| `ms-directml-samples` | DirectML 的说明、发布说明与 NPU 推理示例 | `microsoft/DirectML`，分支 `master` |
| `ms-directx-headers` | DirectX-Headers 的 `include/directx`（含 `d3dx12`） | `microsoft/DirectX-Headers`，tag `v1.618.2`，提交 `dde59d560da2` |
| `ms-directx-headers-tight` | 同一仓库的 `d3d12.h`、`d3d12.idl` 等头文件（另一提交） | `microsoft/DirectX-Headers`，提交 `61c7718954ec` |
| `ms-directx-headers-video-lut` | `d3d12video.h` 与 `d3d12video.idl`（视频处理的查找表相关结构） | `microsoft/DirectX-Headers`，分支 `main` |
| `ms-docs-taskschd-session` | 计划任务的登录类型、`New-ScheduledTaskPrincipal`、会话 0 隔离 | `MicrosoftDocs/win32`、`MicrosoftDocs/windows-powershell-docs`、`MicrosoftDocs/windows-driver-docs` 三处的对应页 |
| `ms-dxgi-swapchain` | DXGI 交换链：呈现、翻转模型、`DXGI_OUTPUT_DESC1` | 未知 |
| `ms-dxva-specs` | DXVA 规范：MPEG-4 Part 2 与 VP8/VP9 的 PDF，以及 DXVA 1.0 的归档页 | `download.microsoft.com` 的两份 PDF 与 Learn 归档页 |
| `ms-hlsl-specs-sm69` | HLSL 规范提案：SM 6.9 必需特性、长向量类型、DXIL 向量、着色器执行重排 | `microsoft/hlsl-specs`，分支 `main` |
| `ms-keyed-mutex-docs` | DXGI 与 D3DKMT 的键控互斥（keyed mutex）页 | `MicrosoftDocs/sdk-api` 与 `MicrosoftDocs/windows-driver-docs-ddi` |
| `ms-learn` | Learn 上的电源与散热、`SetStablePowerState`、`DxgkDdiSetPowerPstate` 等页面（HTML 存档） | 未知 |
| `ms-learn-bugcheck-0x119` | 蓝屏 0x119 `VIDEO_SCHEDULER_INTERNAL_ERROR` 的参数说明 | `MicrosoftDocs/windows-driver-docs`，提交 `c8b09f0934c0` |
| `ms-learn-ctm` | 颜色空间变换与目标伽马：`D3DKMDT_3x4_COLORSPACE_TRANSFORM`、`DXGK_COLORTRANSFORMCAPS` | 未知 |
| `ms-learn-d3dddi-mapgpuvirtualaddress` | `D3DDDI_MAPGPUVIRTUALADDRESS` 结构页 | 未知 |
| `ms-learn-d3dkmt-mapgpuvirtualaddress` | `D3DKMTMapGpuVirtualAddress` 的页 | 未知 |
| `ms-learn-display-hotplug` | 显示热插拔：`DxgkCbIndicateChildStatus` 与相关页 | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-learn-dma-cache` | `KeFlushIoBuffers`、`MmAllocateContiguousNodeMemory`、`PMAP_TRANSFER` | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-learn-dxva-api` | DXVA 与 D3D11 视频处理器：Alpha 填充模式、视频处理器设备的 GUID | 未知 |
| `ms-learn-dxva-concepts` | DXVA-HD 与 DXVA 视频处理的概念页 | 未知 |
| `ms-learn-dxva-legacy` | `dxva.h` 各结构说明页，含 `DXVA_PicParams_MJPEG`、`DXVA_Tile_AV1` | `MicrosoftDocs/windows-driver-docs-ddi` 分支 `staging`（`wdk-ddi-src/content/dxva/`） |
| `ms-learn-ex-timer` | `ExAllocateTimer`、`ExSetTimer`、`ExCancelTimer`、`ExDeleteTimer` | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-learn-hdr-metadata` | HDR10 元数据：`DXGI_HDR_METADATA_HDR10` 与 `D3DDDI_HDR_METADATA_HDR10` | 未知 |
| `ms-learn-i2c` | 显示器 I2C 收发的 DDI（`DxgkDdiI2C_TransmitDataToDisplay` 等） | 未知 |
| `ms-learn-native-wifi-direct` | Wi-Fi Direct 客户端操作与 `OID_DOT11_EXTSTA_CAPABILITY` | 未知 |
| `ms-learn-pfnmapgpuvirtualaddress` | `PFND3DDDI_MAPGPUVIRTUALADDRESSCB` 回调页 | 未知 |
| `ms-learn-pnputil` | `pnputil` 的语法与返回码 | `MicrosoftDocs/windows-driver-docs`，提交 `b1f6aa5c1275` |
| `ms-learn-process-signature` | 进程缓解策略：二进制签名策略、漏洞利用防护参考 | `learn.microsoft.com` 的 win32 与 defender-endpoint 两处 |
| `ms-learn-umdf-power-timeouts` | UMDF 的电源转换时限、宿主失效处置、低功耗状态 | `MicrosoftDocs/windows-driver-docs`，提交 `7fd40adfd95e` |
| `ms-learn-usb-typec` | USB Type-C 端口控制器驱动与 UcmTcpciCx 的页 | `MicrosoftDocs/windows-driver-docs`，提交 `b1f6aa5c1275` |
| `ms-learn-vidmm-budget` | VidMm 的显存预算：`D3DKMTQueryVideoMemoryInfo` | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `ms-openclon12` | 微软 OpenCLOn12 的源码：OpenCL 映射到 D3D12 | `microsoft/OpenCLOn12`，提交 `cdfb061c6d4d` |
| `ms-pix-docs` | PIX 的文档与博客：GPU 捕获、PIX 工具 | `devblogs.microsoft.com/pix` |
| `ms-samples-dda-main` | 桌面复制示例的主文件 `DesktopDuplication.cpp` | `microsoft/Windows-classic-samples`，分支 `main` |
| `ms-sdk-api-capture-dswap` | 桌面复制、`Windows.Graphics.Capture`、DXGI 解码交换链的接口页 | `MicrosoftDocs/win32` 与 `MicrosoftDocs/sdk-api` |
| `ms-sdk-api-cl-dx9-d3d10` | D3D10 与 D3D9 的若干枚举页（`D3D10_QUERY`、`D3D10_RESOURCE_MISC_FLAG` 等） | `MicrosoftDocs/sdk-api`，分支 `docs` |
| `ms-sdk-api-d3d-share-interop` | D3D11 共享资源与互操作：`OpenSharedResource`、资源杂项标志 | `MicrosoftDocs/sdk-api` 分支 `docs` 与 `MicrosoftDocs/win32` |
| `ms-sdk-api-d3d12` | D3D12 接口页：更新与复制平铺映射、资源描述、缓存管线状态、着色器缓存标志 | `MicrosoftDocs/sdk-api`，提交 `656e9656bfae` |
| `ms-sdk-api-d3d12video` | D3D12 视频接口页：解码统计、解码状态、输出流参数、特征数据 | `MicrosoftDocs/sdk-api`，提交 `656e9656bfae` |
| `ms-sdk-api-dxgi-stereo` | 立体显示与显示模式列表：`IsWindowedStereoEnabled`、`GetDisplayModeList1` | `MicrosoftDocs/sdk-api` 与 `MicrosoftDocs/windows-driver-docs-ddi` |
| `ms-sdk-api-dxgi-yuv` | `IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle` | 未知 |
| `ms-sdk-api-mf` | Media Foundation 与 Codec API 的接口页：`mfapi`、`codecapi`、`ICodecAPI`、`IMFActivate` | `MicrosoftDocs/sdk-api`，提交 `656e9656bfae` |
| `ms-vk-hdr-refs` | `IDXGISwapChain3::GetCurrentBackBufferIndex` 与 HDR 交换链相关的两页 | `MicrosoftDocs/sdk-api` 提交 `656e9656bfae`、`MicrosoftDocs/win32` 提交 `bc82a65f74ef` |
| `ms-wdd-dch` | 通用驱动（DCH）、INF 核对、ApiValidator、驱动卸载的说明页 | `MicrosoftDocs/windows-driver-docs` 提交 `7fd40adfd95e`、`MicrosoftDocs/win32` |
| `ms-win32-d3d11-tiled` | D3D11 平铺资源的概念页（tier 1/2） | `MicrosoftDocs/win32`，提交 `bc82a65f74ef` |
| `ms-win32-d3d9-asm` | Direct3D 9 着色器汇编参考：寄存器、指令、修饰符 | `MicrosoftDocs/win32`，提交 `bc82a65f74ef` |
| `ms-win32-d3d9ex-sharing` | D3D9Ex 与 D3D9On12、跨 API 表面共享的页 | `MicrosoftDocs/win32`，分支 `docs` |
| `ms-win32-direct3d12` | D3D12 概念页：谓词、子资源、共享堆、功能级别、平铺资源 | `MicrosoftDocs/win32`，提交 `bc82a65f74ef` |
| `ms-win32-dxgi-formats` | D3D12 各功能级别的格式支持表 | 未知 |
| `ms-win32-dxgi-formats-fl111` | D3D 11.1 与 12.1 的格式支持表 | `MicrosoftDocs/win32`，提交 `bc82a65f74ef` |
| `ms-win32-medfound` | Media Foundation 与 Codec API 属性：MPEG-2 解码器、8 位 YUV 格式、认证配置、DXVA 视频处理 | `MicrosoftDocs/win32`，提交 `bc82a65f74ef` |
| `wdf-fxsystemworkitem` | WDF 的 `FxSystemWorkItem` 实现：工作项与中断断开、排队的交互 | `microsoft/Windows-Driver-Frameworks`，提交 `b6191d954344` |
| `wdk-arm64-10.0.28000.1-rtm` | WDK ARM64 的 RTM 包（头文件与库） | NuGet `Microsoft.Windows.WDK.arm64`，版本 `10.0.28000.1-rtm` |
| `wdk-arm64-10.0.28000.1761-preview` | WDK ARM64 的预览包 | NuGet `Microsoft.Windows.WDK.arm64`，版本 `10.0.28000.1761-preview` |
| `wdk-arm64-10.0.28000.1839` | WDK ARM64 的 1839 包（`d3d12umddi.h` 取自这里） | NuGet `Microsoft.Windows.WDK.arm64`，版本 `10.0.28000.1839` |
| `wdk-arm64-28000.2526` | WDK ARM64 的另一版包（`d3d12umddi.h`） | 未知 |
| `winpixeventruntime` | PIX 事件运行时的头文件与库 | 未知 |
| `windows-driver-docs` | Windows 驱动文档仓库的 `display` 等目录：TDR、翻转队列、错误处理、多平面覆盖 | `MicrosoftDocs/windows-driver-docs`，提交 `b1f6aa5c1275` |
| `windows-driver-docs-ddi` | 驱动 DDI 页全量（`wdk-ddi-src/content/`） | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `windows-driver-docs-ddi-dispmprt` | 同一仓库的 `dispmprt/`：显示端口驱动接口，含 `DRIVER_INITIALIZATION_DATA` | `MicrosoftDocs/windows-driver-docs-ddi`，提交 `7515063cea4c` |
| `windows-driver-docs-develop` | 驱动隔离、从驱动商店运行两页 | `MicrosoftDocs/windows-driver-docs`，分支 `staging` |
| `windows-driver-docs-stream` | AVStream、音频端点、ACX 的文档页 | `MicrosoftDocs/windows-driver-docs`，提交 `b1f6aa5c1275` |
| `windows-driver-samples-stream` | AVStream 与 ACX 的驱动示例（`avshws`、`avssamp`、音频 ACX 样例） | `microsoft/Windows-driver-samples`，提交 `f4c1ff842b6a` |
| `windows-driver-samples-typec` | UcmTcpciCx 客户端示例与 UcmCxUcsi 示例 | `microsoft/Windows-driver-samples`，提交 `f4c1ff842b6a` |

## 4. Khronos 规范与工具（8 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `vulkan-docs` | Vulkan 规范与 `xml/vk.xml`：同步、内存、查询、WSI 等章节 | `KhronosGroup/Vulkan-Docs`，tag `v1.4.367`，提交 `b94f8bd2d004` |
| `vulkan-headers-v1.4.337` | Vulkan 头文件与注册表 | `KhronosGroup/Vulkan-Headers`，tag `v1.4.337` |
| `khr-vulkan-loader-win` | Vulkan 加载器在 Windows 上找 ICD 的源码（`loader_windows.c`）与驱动接口文档 | `KhronosGroup/Vulkan-Loader`，分支 `main`，提交 `7d76ff3c3eac` |
| `khr-opencl-icd-loader-win` | OpenCL ICD 加载器在 Windows 上的实现：注册表与应用包两条路径 | `KhronosGroup/OpenCL-ICD-Loader`，分支 `main`，提交 `d0be526adb15` |
| `khr-gl-wgl-dx-interop` | `WGL_NV_DX_interop`、`EXT_external_objects` 等跨 API 共享扩展的规范 | `registry.khronos.org/OpenGL/extensions` |
| `khr-spirv-long-vector` | SPIR-V 长向量扩展规范 | `KhronosGroup/SPIRV-Registry`，分支 `main`，提交 `e48d84a76898` |
| `khronos-mesh-ext` | 网格着色扩展的 GLSL 与 SPIR-V 规范 | `KhronosGroup/GLSL` 与 `SPIRV-Registry`，分支 `main` |
| `opencl-docs` | OpenCL 规范的源文件，含运行时层章节 | `KhronosGroup/OpenCL-Docs`，提交 `cc49096c39ca` |

## 5. Linux 与瑞芯微内核源码（25 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `linux-mainline-video` | 主线 Linux 的瑞芯微视频单元：VPU981（AV1）驱动、rkvdec、IOMMU、CRU、设备树 | `torvalds/linux`，tag `v7.4-rc1`，提交 `6628e7d4c6b2` |
| `linux-mainline-hdmirx` | 主线 HDMI 接收控制器驱动（`snps_hdmirx`）、pinctrl 与 RK3588 设备树 | `torvalds/linux`，tag `v7.4-rc1`，提交 `6628e7d4c6b2` |
| `linux-mainline-typec-dp` | 主线 FUSB302、USBDP PHY、DW DP、RK3588 时钟与 VOP2 寄存器 | `torvalds/linux`，tag `v7.4-rc1`，提交 `6628e7d4c6b2` |
| `linux-mainline-vop2` | 主线 VOP2 驱动的三个文件：`rockchip_drm_vop2.c`、`rockchip_vop2_reg.c`、`rockchip_drm_vop.h` | `torvalds/linux`，分支 `master`，提交 `7b63ef2d55f2`（2026-10-07） |
| `linux-mainline-panthor` | 主线 panthor 驱动与 drm 调度器：MMU、调度、固件、堆 | `torvalds/linux`，提交 `c44104f3642d` |
| `linux-7.4-rc1-files` | devfreq、温控、OPP、时钟的若干文件（RK3588 的调频与测温） | 未知 |
| `linux-dp-helper-sdp` | DP 辅助函数与 SDP 打包、VOP2 输出模式常量 | `torvalds/linux`，tag `v7.4-rc1`，提交 `6628e7d4c6b2` |
| `linux-drm-modes` | `drm_modes.c`、`drm_mode.h`、`hdmi.h`：显示模式解析与 CEA 时序 | `torvalds/linux`，分支 `master`（取回时的提交未记录） |
| `linux-drm-vrr` | 可变刷新率：`drm_edid.h` 与 Intel、AMD 的 VRR 实现 | `torvalds/linux`，分支 `master`，提交 `8d7fe9885c62` |
| `linux-drm-dp-mst` | DP 多流拓扑管理 `drm_dp_mst_topology.c` | `torvalds/linux`，tag `v7.4-rc1`，提交 `6628e7d4c6b2` |
| `linux-hdmi-audio` | EDID 解析、DW HDMI QP 桥、HDMI 音频（ELD）与瑞芯微 HDMI 驱动 | 未知 |
| `linux-gpio-rockchip` | 瑞芯微 GPIO 驱动 `gpio-rockchip.c` | 未知 |
| `rockchip-kernel-6.1-mpp` | 瑞芯微 6.1 内核的视频单元部分：MPP、RGA3 寄存器、IOMMU、设备树 | `rockchip-linux/kernel`，分支 `develop-6.1`，提交 `77168c8d5ab8` |
| `rockchip-kernel-6.1-hdmirx` | 瑞芯微 6.1 内核的 HDMI 接收驱动与 I2S、HDMI 音频 | `rockchip-linux/kernel`，分支 `develop-6.1`，提交 `77168c8d5ab8` |
| `rockchip-kernel-6.1-crosscheck` | 同一内核的显示驱动五个文件（与主线核对用） | `rockchip-linux/kernel`，提交 `77168c8d5ab8` |
| `rockchip-kernel-bifrost` | 瑞芯微内核里的 Mali Bifrost（kbase）驱动，含 CSF 调度 | `rockchip-linux/kernel`，提交 `77168c8d5ab8` |
| `rockchip-kernel-vop2` | 瑞芯微内核的 VOP2 驱动：`rockchip_drm_vop2.c`、`rockchip_vop2_reg.c`、寄存器头 | `rockchip-linux/kernel`，提交 `77168c8d5ab8` |
| `rockchip-kernel-rk3588s-dtsi` | `rk3588s.dtsi`：RK3588S 的节点与地址 | `rockchip-linux/kernel`，分支 `develop-6.1` |
| `rockchip-bsp-hdmi-qp` | 瑞芯微内核的 HDMI QP 控制器驱动 `dw-hdmi-qp.c` | `rockchip-linux/kernel`，提交 `77168c8d5ab8` |
| `rockchip-bsp-hdmi-qp-rockchip` | HDMI QP 的瑞芯微 glue 驱动 `dw_hdmi_qp-rockchip.c` | 未知 |
| `rockchip-bsp-hdptx-phy` | HDMI TX PHY（Samsung HDPTX）驱动 `phy-rockchip-samsung-hdptx.c` | 未知 |
| `armbian-linux-rockchip-typec-dp` | Armbian 的 rockchip 内核：DW DP、USBDP PHY、FUSB302、RK3588S 设备树 | `armbian/linux-rockchip`，提交 `372ce582b94a` |
| `rockchip-mpp` | 瑞芯微 MPP：H.264/H.265/VP9 解码 HAL、编码器与码率控制 | `rockchip-linux/mpp`，提交 `7916c3cc000f` |
| `librga` | 瑞芯微 RGA 用户态库的文档与头文件（`im2d_type.h` 等） | `airockchip/librga`，提交 `2b32edcb97b6` |
| `librga-src` | RGA 用户态库的源码（多核 RGA3 版 linux-rga） | 镜像 `JeffyCN/mirrors`，提交 `57a1067a246c` |

## 6. mesa 与开源图形栈（28 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `mesa-main` | mesa 主线：panfrost 的 Vulkan 驱动（panvk）、D3D12 上的 Vulkan 驱动（dzn）、`pan_mod` 等 | `gitlab.freedesktop.org/mesa/mesa`，提交 `98fc8b8f62a5` |
| `mesa-upstream-history` | 同一仓库的另一份检出，用于查旧实现与提交历史 | `gitlab.freedesktop.org/mesa/mesa`，提交 `681b4df9a55d` |
| `mesa-mr45181` | 合并请求 45181（SPIR-V 长向量支持）的补丁系列 | `gitlab.freedesktop.org/mesa/mesa` 合并请求 45181，提交 `fef00314b672`、`307e4b6d857a` |
| `mesa-vtn-constants-split` | 合并请求 45411：`vtn_constants.c` 的拆分 | `gitlab.freedesktop.org/mesa/mesa` 合并请求 45411，提交 `41cbb3abc8b9`、`0328bb92ca12` |
| `fdo-mesa-mr45181-long-vector` | 同一合并请求的 `.diff` 与提交列表（JSON） | `gitlab.freedesktop.org/mesa/mesa` 合并请求 45181 |
| `fdo-mesa-printf-align-shuffle-intel` | mesa 的若干上游补丁：printf 对齐、shuffle、Intel 相关 | 未知 |
| `fdo-panfrost-sparse3d` | panfrost 的稀疏 3D 议题与相关合并请求 | `gitlab.freedesktop.org` 项目 `panfrost/mesa` 议题 242、项目 176 的合并请求 |
| `freedesktop-panfrost-sparse-issues` | 同一项目的议题 237、242：PanVK 稀疏能力的缺口 | `gitlab.freedesktop.org` 项目 `panfrost/mesa` 的议题页 |
| `zink-fault-upstream-20261130` | zink 页错误处理的上游补丁 | 未知 |
| `dxvk` | DXVK：D3D11/D3D9 到 Vulkan 的交换链、设备与资源实现 | `doitsujin/dxvk`，提交 `3d584633c1b2` |
| `dxbc-spirv` | DXBC 到 SPIR-V 的转换器 | `doitsujin/dxbc-spirv`，提交 `76236b827e95` |
| `dxil-spirv` | DXIL 到 SPIR-V 的转换器 | `HansKristian-Work/dxil-spirv`，提交 `bb7e3607b868` |
| `vkd3d-proton` | vkd3d-proton：D3D12 到 Vulkan 的命令、状态、设备、资源与着色器转换 | `HansKristian-Work/vkd3d-proton`，版本 0.49，提交 `8293130ebe37` |
| `google-dawn-d3d12` | Dawn 的 D3D12 后端与 Chromium 的 WebGPU 黑名单 | `google/dawn` 提交 `2abcbbc2fa52`、`chromium/chromium` 提交 `e7a138a44834` |
| `google-dawn-adapter` | Chromium 的 WebGPU 适配器枚举与 GPU 偏好（`webgpu_decoder_impl.cc` 等） | `chromium/chromium` 提交 `e7a138a44834`、`google/dawn` 提交 `2abcbbc2fa52` |
| `google-dawn-adapter-2` | Chromium 的 GPU 数据管理与日志（`gpu_data_manager_impl_private.cc`、`base/vlog.cc`） | `chromium/chromium` 提交 `e7a138a44834` |
| `google-dawn-vulkan` | Dawn 的 Vulkan 后端与动态库加载 | `google/dawn` 提交 `2abcbbc2fa52` |
| `godot-d3d12-driver` | Godot 的 D3D12 渲染驱动与 Windows 显示服务 | `godotengine/godot`，tag `4.7.2-stable`，提交 `ed1daf0bf001` |
| `chromium-gpu-sandbox` | Chromium 的 GPU 进程沙箱与进程宿主 | `chromium/chromium`，提交 `5cf4af13e872` |
| `chromium-gpu-sandbox-2` | 同一提交的另一批文件（`gpu_process_host.cc` 等） | `chromium/chromium`，提交 `5cf4af13e872` |
| `chromium-dcomp-swapchain` | Chromium 的 DirectComposition 交换链与叠加支持 | `chromium/chromium`，提交 `46500789a8e6` |
| `chromium-media-apps` | Chromium 的解码器名、WebRTC 编解码与录制相关源码（11 个文件） | `chromium/chromium`，提交 `46500789a8e6` |
| `chromium-media-select` | Chromium 的解码器选择、D3D 解码能力与编码器工厂源码（9 个文件） | `chromium/chromium`，提交 `46500789a8e6` |
| `chromium-mf-encode` | Chromium 的 Media Foundation 硬件编码代码（8 个文件） | `chromium/chromium`，提交 `46500789a8e6` |
| `wine-d3d9` | Wine 的 D3D9 设备测试（`tests`） | 未知 |
| `wine-d3d9-visual` | Wine D3D9 可视测试程序的源码 | 未知 |
| `devtools-protocol` | Chrome 开发者工具协议的 `browser_protocol.json`（协议版本 1.3） | `ChromeDevTools/devtools-protocol`，提交 `95a78c6e647e` |
| `cpu-gpu-coherency` | 一致性对照用的一组下载件：Windows 的 DDI 页、Linux 的 `io.h` 与 `drm_gem_shmem_helper.c` | `MicrosoftDocs/windows-driver-docs-ddi` 提交 `7515063cea4c`、`torvalds/linux` 提交 `c44104f3642d` |

## 7. 编解码规范、参考软件与码流（29 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `libvpx-vp9` | libvpx 的 VP9 解码器源文件（`vp9_decodeframe.c`、`vp9_entropymode.c` 等） | `webmproject/libvpx`，tag `v1.17.0` |
| `libvpx-vp9-full` | libvpx 的 VP9 一致性码流全组 | `downloads.webmproject.org/test_data/libvpx`，与 libvpx `v1.17.0` 的 `test/test_vectors.cc` 对应 |
| `libvpx-vectors` | libvpx 一致性码流测试向量，含逐帧 MD5 | `downloads.webmproject.org/test_data/libvpx`，对应 `v1.17.0` 的 `test_vectors.cc` |
| `libvpx-vp8-vectors` | VP8 测试向量 `vp80-00-comprehensive-001`～`018` 与逐帧 MD5 | `storage.googleapis.com/downloads.webmproject.org/test_data/libvpx` |
| `libaom` | libaom：AV1 编解码与 `aomdec` | `aomedia.googlesource.com/aom`，tag `v3.15.3`，提交 `b141d9c45db2` |
| `aom-test-data` | libaom 的 AV1 测试向量 | `storage.googleapis.com/aom-test-data` |
| `aom-av1-vectors` | 补 `aom-test-data` 缺的 AV1 向量：单色、10 位等 | `storage.googleapis.com/aom-test-data` |
| `aom-av1-full` | AV1 测试码流全组 | `storage.googleapis.com/aom-test-data` |
| `argon-av1-streams` | AV1 解码器验证工具（argon）的基础与扩展档次码流 | `aom-cwg-av1-argon-streams-public` 的 `v2.1.1` 压缩包 |
| `av1-spec` | AV1 码流与解码过程规范（PDF） | `aomediacodec.github.io/av1-spec/av1-spec.pdf` |
| `vp8-test-vectors` | WebM 项目的 VP8 测试向量全组（61 段）与逐帧 MD5 | `webmproject/vp8-test-vectors`，提交 `8afcf0579a9d` |
| `vp9-bitstream-spec` | VP9 码流与解码过程规范 | `storage.googleapis.com/downloads.webmproject.org/docs/vp9` 的 0.7 草案（2017-02-22） |
| `rfc6386` | RFC 6386：VP8 数据格式与解码指南 | `rfc-editor.org/rfc/rfc6386` |
| `itu-h262` | ITU-T H.262（MPEG-2 视频，2000 年版）与第 1 号勘误、修正 | `itu.int/rec/T-REC-H.262`，2000-02 版 |
| `itu-h264` | ITU-T H.264（2026-06 版，PDF） | 未知 |
| `itu-h265` | ITU-T H.265（2026-01 版，PDF） | `itu.int/rec/T-REC-H.265`，2026-01 版 |
| `itu-t81-w3c` | ITU-T T.81（JPEG 基线规范）的 W3C 存档副本 | `w3.org/Graphics/JPEG/itu-t81.pdf` |
| `hm-hevc` | HEVC 参考软件 HM 的源码 | `vcgit.hhi.fraunhofer.de/jvet/HM`，tag `HM-19.0` |
| `jm-19.0` | H.264 参考软件 JM 19.0（`ldecod` 等） | `iphome.hhi.de/suehring/tml/download/jm19.0.zip` |
| `jvt-conformance` | H.264.1 一致性码流子集（AVCv1 与 FRExt 两个目录） | `itu.int/wftp3/av-arch/jvt-site/draft_conformance` |
| `jvt-conformance-full` | H.264 一致性码流全组（AVC 第 1 版与 FRExt） | `itu.int/wftp3/av-arch/jvt-site/draft_conformance` |
| `jctvc-conformance` | H.265.1 一致性码流：JCT-VC 的 `HEVC_v1` 全组（147 个） | `itu.int/wftp3/av-arch/jctvc-site/bitstream_exchange/draft_conformance/HEVC_v1` |
| `mpeg2-fate-samples` | MPEG-2 视频样本：FFmpeg FATE 样本库 `mpeg2/` 全部 9 个 | `fate-suite.ffmpeg.org/mpeg2` |
| `jpeg-testimages` | JPEG 测试图：libjpeg-turbo 的 `testimages/` 与 FATE 的 `jpg/`、`exif/`、`mjpeg/` | libjpeg-turbo 提交 `3ef3367eb68a`、`fate-suite.ffmpeg.org` |
| `ffmpeg-libavcodec` | FFmpeg 的 `libavcodec/`：VP9 解码、Vulkan 编码、DXVA 与硬件编码基类 | `FFmpeg/FFmpeg`，提交 `3d16b774d71b` |
| `ffmpeg-libavutil` | FFmpeg 的 `libavutil/` Vulkan 部分：执行、等待与查询读取 | `FFmpeg/FFmpeg`，提交 `3d16b774d71b` |
| `ffmpeg-libavdevice` | FFmpeg 的 `libavdevice/`，含 `dshow.c` | `FFmpeg/FFmpeg`，提交 `3a78197c4c96` |
| `ffmpeg-win64` | FFmpeg 的 Windows x64 构建，作参照解码器 | `BtbN/FFmpeg-Builds` 的 `latest` 版 `win64-gpl` 包 |
| `fluster` | 一致性测试运行器 fluster，含 AV1、MPEG-2 的测试套件定义 | `fluendo/fluster`，提交 `8a660477efa6` |

## 8. 硬件文档与数据手册（6 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `rk3588-trm` | RK3588 技术参考手册（TRM V1.0，2022-03-09），含各章抽出的文本 | `FanX-Tek/rk3588-TRM-and-Datasheet` 的两册 PDF |
| `rk3588-trm-dptx-text` | 同一 TRM 第二册第 9 章（DPTX）的文本 | 从 `rk3588-trm` 的第二册 PDF 抽出，PDF 页 1099～1146 |
| `arm-arm-ddi0487` | Arm 架构参考手册 DDI0487 M.d（A-profile） | `developer.arm.com` 手动下载，原始 URL 未记录 |
| `fusb302b-datasheet` | onsemi FUSB302B 数据手册 | `onsemi.com/download/data-sheet/pdf/fusb302b-d.pdf` |
| `runic-rs0102-datasheet` | 润石 RS0102 电平转换器的数据手册（REV A.6，PDF） | 未知 |
| `usb-typec-specs` | USB-IF 规范：TCPCI 2.0 v1.3、USB PD 3.2 v1.2、Type-C 2.4 | `usb.org` 的对应 PDF 与压缩包 |

## 9. 其它第三方资料（8 个）

| 目录 | 内容 | 来源与版本 |
|---|---|---|
| `obs-studio-win-dshow` | OBS Studio 的 dshow 采集插件源码 | `obsproject/obs-studio`，tag `33.0.1`，提交 `65c320b46e1a` |
| `libdshowcapture` | DirectShow 采集库（OBS 使用） | `obsproject/libdshowcapture`，提交 `c13d4b7b0c66` |
| `webrtc-samples` | WebRTC 示例页的两个 `main.js`：回环与画布推流 | `webrtc/samples`，提交 `6bd116932df2` |
| `w3c-webrtc-stats` | W3C《WebRTC 统计 API 的标识符》编辑稿源文件 | `w3c.github.io/webrtc-stats` |
| `w3c-video-capture-rate` | WICG 与 W3C 的采集帧率、采集变换规范（`video-rvfc`、`mediacapture-transform`） | `wicg.github.io`、`w3c.github.io`，2026-11-29 取回 |
| `hostap` | `wpa_supplicant` 与 `hostapd`：P2P 的信息元素与协商 | `w1.fi/hostap.git`，提交 `1fb0f92cb828` |
| `zlib-wrap` | zlib 1.3.1 源码包与 meson 补丁（构建输入） | `mesonbuild/wrapdb` 的 `zlib_1.3.1-1` 发布件 |
| `vendor-gpu-inf` | Intel 与 NVIDIA 显卡驱动的 INF：别的厂商怎样注册硬件 MFT 与 COM 类 | 取自对应驱动包；Intel `DriverVer` 32.0.101.7088、NVIDIA 32.0.16.1088 |

## 10. 来源未知的目录

表里"来源与版本"写"未知"的共 28 个目录。它们的共同点是：既不是 git 检出，也没有 `SOURCE.md` 或 `SOURCE.txt`。

- 内容都是手工拷入的零散资料：Learn 或 MSDN 页面的 HTML 存档、单个 PDF 规范、单个 `.c` 或 `.h` 文件、某版 WDK 包解开后的片段。
- 拷入时没有记下 URL 与日期，事后也无法从文件内容可靠地反推版本（页面会改版、头文件会随 SDK 更新）。个别目录能从文件名看出规范版本，例如 `itu-h264` 的文件名是 `T-REC-H.264-202606-I`，即 2026-06 版；但这仍不是一条可复现的出处。
- 因此这些目录不能当作可复现的出处：引用它们的内容时，请回到第 11 节列出的上游地址核对；需要固定版本时按下面的办法重新取一份并补上 `SOURCE.md`。

## 11. 重新取

多数目录只用到某个仓库里的几个文件，不必整份克隆。两种做法都可行：

- 整份克隆再切到表里的提交：`git clone <仓库 URL> ext-src/<目录>`，然后 `git -C ext-src/<目录> checkout <提交号或 tag>`。占用空间大，但路径与行号都能对上。
- 按 `SOURCE.md` 记的路径逐文件取：`raw.githubusercontent.com/<org>/<repo>/<提交号>/<路径>`，或 gitlab、googlesource 的对应原始文件地址。体积小，适合只查几页文档或几个源文件。

各仓库的入口：

| 资料 | 仓库或地址 |
|---|---|
| Linux 主线 | `https://github.com/torvalds/linux`，表里的 `v7.4-rc1` 是 tag，`master` 的提交按表里的号取 |
| 瑞芯微内核 | `https://github.com/rockchip-linux/kernel`，分支 `develop-6.1` |
| 瑞芯微 MPP、RGA | `https://github.com/rockchip-linux/mpp`、`https://github.com/airockchip/librga` |
| Armbian 的 rockchip 内核 | `https://github.com/armbian/linux-rockchip` |
| mesa | `https://gitlab.freedesktop.org/mesa/mesa`，合并请求用同一站点的 `/-/merge_requests/<号>` |
| 微软文档与头文件 | `https://github.com/MicrosoftDocs/windows-driver-docs`、`https://github.com/MicrosoftDocs/windows-driver-docs-ddi`、`https://github.com/MicrosoftDocs/sdk-api`、`https://github.com/MicrosoftDocs/win32` |
| DirectX 规范与示例 | `https://github.com/microsoft/DirectX-Specs`、`https://github.com/microsoft/DirectX-Headers`、`https://github.com/microsoft/graphics-driver-samples`、`https://github.com/microsoft/Windows-driver-samples` |
| WDK ARM64 | NuGet 包 `Microsoft.Windows.WDK.arm64`，按表里的版本号取 `.nupkg` |
| Khronos | `https://github.com/KhronosGroup/Vulkan-Docs`、`Vulkan-Headers`、`Vulkan-Loader`、`SPIRV-Registry`；扩展文本在 `https://registry.khronos.org` |
| 编解码规范 | `https://www.itu.int/rec/`（H.262、H.264、H.265、T.81），`https://aomediacodec.github.io/av1-spec/`，`https://www.rfc-editor.org/rfc/rfc6386` |
| 参考软件 | `https://vcgit.hhi.fraunhofer.de/jvet/HM`（HEVC）、`https://iphome.hhi.de/suehring/tml/`（JM）、`https://aomedia.googlesource.com/aom`、`https://github.com/webmproject/libvpx` |
| 一致性码流 | `https://www.itu.int/wftp3/av-arch/` 下 `jvt-site/` 与 `jctvc-site/`；WebM 与 AV1 的码流在 `https://storage.googleapis.com/downloads.webmproject.org/test_data/libvpx/` 与 `https://storage.googleapis.com/aom-test-data/` |
| 测试样本 | `https://fate-suite.ffmpeg.org`、`https://github.com/webmproject/vp8-test-vectors`、`https://github.com/fluendo/fluster` |
| 其它源码 | `https://github.com/doitsujin/dxvk`、`dxbc-spirv`，`https://github.com/HansKristian-Work/vkd3d-proton`、`dxil-spirv`，`https://github.com/google/dawn`，`https://chromium.googlesource.com/chromium/src`，`https://github.com/godotengine/godot`，`https://github.com/obsproject/obs-studio`、`libdshowcapture`，`https://w1.fi/hostap.git` |

重新取之后建议在同目录补一份 `SOURCE.md`：写清取回日期、URL、提交或 tag、许可，以及每个文件的字节数与 SHA-256。判断"代码与资料是否对得上"用的是这份记录，缺了它就只能靠文件名猜版本。

## 12. 按项目与版本写的出处

另有一些出处标签不指 `ext-src` 的目录，写成 `[参考: <项目> <版本>/<路径>:<行>]`：路径相对该项目源码树的根，版本是 tag、提交号（前 12 位）或发布包的版本号。按下表取同一版本的源码，路径与行号就能对上。

| 项目 | 上游 URL | 版本 | 标签里的写法 |
|---|---|---|---|
| VK-GL-CTS | `https://github.com/KhronosGroup/VK-GL-CTS` | tag `vulkan-cts-1.4.4.2`，提交 `aa481ab6eb66` | `VK-GL-CTS vulkan-cts-1.4.4.2/<路径>` |
| OpenCL-CTS | `https://github.com/KhronosGroup/OpenCL-CTS` | 提交 `43111c0c7c7f` | `OpenCL-CTS 43111c0c7c7f/<路径>` |
| OpenCL-ICD-Loader | `https://github.com/KhronosGroup/OpenCL-ICD-Loader` | tag `v2026.05.29` | `OpenCL-ICD-Loader v2026.05.29/<路径>` |
| OpenCL-Headers | `https://github.com/KhronosGroup/OpenCL-Headers` | tag `v2026.05.29` | `OpenCL-Headers v2026.05.29/<路径>` |
| mesa | `https://gitlab.freedesktop.org/mesa/mesa`，发布包在 `https://archive.mesa3d.org/` | 发布包 `mesa-26.0.8.tar.xz`（本项目 mesa 派生仓库的根提交即原样导入的这个包）、`mesa-26.2.5.tar.xz`、`mesa-26.3.0-rc2.tar.xz` | `mesa 26.0.8/<路径>`、`mesa 26.2.5/<路径>`、`mesa 26.3.0-rc2/<路径>` |
| DirectX-Graphics-Samples | `https://github.com/microsoft/DirectX-Graphics-Samples` | 提交 `68a2b1e97f71` | `DirectX-Graphics-Samples 68a2b1e97f71/<路径>` |
| ncnn | `https://github.com/Tencent/ncnn` | tag `20261020`，发布件 `ncnn-20261020-full-source.zip`（含子模块） | `ncnn 20261020/<路径>` |
| llama.cpp | `https://github.com/ggml-org/llama.cpp` | tag `b11963`；另有 `v0.7.0`（源码包 `llama.cpp-v0.7.0.tar.gz`） | `llama.cpp b11963/<路径>`、`llama.cpp v0.7.0/<路径>` |
| Ollama | `https://github.com/ollama/ollama` | tag `v0.40.13`；Windows ARM64 发布包取同一 release 的压缩包 | 源码写 `Ollama v0.40.13/<路径>`，发布包写 `Ollama v0.40.13 Windows ARM64 发布包:<包内路径>` |
