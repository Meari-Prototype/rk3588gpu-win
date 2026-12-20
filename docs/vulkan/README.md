---
id: VK
title: Vulkan 驱动
paths: []
---
# Vulkan 驱动

上级：[文档总入口](../README.md)。

Vulkan 驱动是 mesa 的 PanVK。本项目只改它对接 Windows 的部分：经 WDDM 枚举适配器、GPU 虚拟地址由驱动自己管、同步对象落在 dxgkrnl 的监视栅栏上、提交经 KMT 传输直调 D3DKMT、窗口呈现分硬件与软件两条路径。上游的着色器预处理与命令录制框架保留，本项目的改动落在光栅化补齐、几何模拟、显存分配与提交路径上。

## 组件总览

| 中模块 | 管什么 | 下级小模块 | 文档 |
|---|---|---|---|
| Vulkan 设备与内存 | 找 GPU、管显存与同步对象 | 设备枚举、显存与地址映射、同步对象、原生栅栏等待 | [README](device-memory/README.md) |
| Vulkan 命令执行 | 命令的录制与提交 | 计算、图形、设备丢失 | [README](commands/README.md) |
| 几何、细分与流输出 | 用计算模拟几何与细分，流输出、管线统计与有副作用的顶点着色器 | 几何着色器、细分、变换反馈、管线统计、顶点副作用 | [README](gs-tess-so/README.md) |
| 光栅化补齐 | 硬件没有的视口、裁剪剔除、填充模式、采样位置与分层输出 | 多视口与裁剪数组、裁剪与剔除距离、线框与点填充、着色器输出层号与视口号、采样位置 | [README](raster/README.md) |
| Vulkan 窗口显示与应用验证 | 表面与交换链、画面到窗口、用实际应用验证 | 窗口表面与交换链、桌面会话中的显示、硬件呈现、实际应用 | [README](wsi/README.md) |

## 中模块之间的配合

下级模块各自写了内部做法，这里只写跨中模块的共用关系：

- varying 固定槽是光栅化补齐与几何、细分与流输出的共用底座。光栅化补齐按能力位决定哪些特殊 varying 进掩码；几何、细分与流输出的直通几何着色器与多边形模式几何着色器按同一个掩码移动距离槽与视口号槽。两边的槽次序不同步时，顶点端写的位置与片元端读的位置对不上。
- 命令执行里的图形模块发几何派发链与 rast 的 IDVS；派发链的各段、heap 与统计口径由几何、细分与流输出写，图形模块只负责在绘制命令上接进来。
- 计算模块的 WLS 与 TLS 从设备与内存的 GPU VA 堆分配。地址堆耗尽时 `vkEndCommandBuffer` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`；WLS 的复用环与 TLS 的命令池共用是为这张堆做的。
- 窗口显示与应用验证的交换链图像按 NT 句柄导入，导入路径与格式表在设备与内存的显存模块；呈现前的等待用设备与内存的同步对象。
- 设备丢失是中模块共用的终态：等待、提交、信号任一步失败就把队列标成设备丢失，后续提交持续回 `VK_ERROR_DEVICE_LOST`；内核侧的复位见 [GPU 内核驱动 › 故障与恢复](../kmd/recovery/README.md)，应用侧的行为见 [Vulkan 命令执行 › 设备丢失](commands/device-lost/README.md)。

## 跨中模块的流程：从建设备到第一帧上屏

1. 枚举与设备：经 D3DKMT 枚举适配器，按私有数据头认出本驱动的适配器；按 LUID 打开适配器、建设备，显存按指定地址映射。见 [Vulkan 设备与内存 › 设备从枚举到映射显存](device-memory/README.md#设备从枚举到映射显存)。
2. 提交：一次 `vkQueueSubmit` 按"GPU 等待 → 提交 → GPU 信号"进 D3DKMT，一次至多八条命令流，超出拆成多次。见 [Vulkan 命令执行 › 三个小模块共用的两个事实](commands/README.md#三个小模块共用的两个事实)。
3. 呈现：会话 1 缺省走硬件呈现，交换链图像是 D3D11 共享纹理，经 D3D11 合成交换链交给 dwm；判成软件路径时，一帧有一次 GPU 拷贝、一次 CPU 等待和两次 CPU 拷贝，最后画到窗口。见 [Vulkan 窗口显示与应用验证 › 一帧从 vkQueuePresentKHR 到窗口](wsi/README.md#小模块之间的配合)。

## 与其他大模块的接口

### 用户态公共层

- 内核调用全部经 [kmod Windows 后端](../umd-common/kmod-win/README.md)的 KMT 传输层：打开适配器与建设备、建分配与映射、组提交、监视栅栏等待；各中模块各用一段，入口见该大模块的 README。
- PanVK 编出的 SPIR-V 由 [Mali 编译器](../umd-common/shader-compiler/compiler/README.md)编成 Mali 指令。

### GPU 内核驱动

- Vulkan 驱动不经 D3D 运行时：内核调用全部落在 kmod Windows 后端的 KMT 传输层直调 `D3DKMT*`；D3D 用户态驱动走运行时回调，两种通道的差别见[任务提交 › 三种传输层](../umd-common/kmod-win/submission/README.md#三种传输层)。
- 组提交、门铃、fence 上报与设备移除转换的内核侧见 [GPU 内核驱动 › 调度与提交](../kmd/scheduling/README.md)。

### 安装与发布

- ICD 三件（`vulkan_panfrost.dll`、`libgallium_wgl.dll`、`panfrost_icd.aarch64.json`）随 GPU 内核驱动的 INF 装进驱动库，`VulkanDriverName` 等注册值挂在 GPU 适配器的软件键上（`driver/rk3588gpu.inf`），见 [图形接口注册迁移](../install/package/api-registration/README.md)。
- Khronos 注册：首次安装缺省把 `C:\rock5t\gpu\vulkan\panfrost_icd.aarch64.json` 写进 `HKLM\SOFTWARE\Khronos\Vulkan\Drivers`（REG_DWORD 0），`-NoVulkan` 或 `-NoKhronos` 才跳过（`tools/install-gpu.ps1`、`tools/install-vulkan.ps1`），见 [安装与恢复](../install/setup/README.md)。

### OpenGL 库

- zink 经系统的 `vulkan-1.dll` 按加载器的 ICD 注册找到本驱动，kopper 复用本大模块的交换链，见 [OpenGL 转换与窗口](../opengl/zink/README.md)。

加速结构与光线查询在 PanVK 一侧的实现写在 D3D12 高级能力里：加速结构的 BVH 格式、构建接线、软件遍历、四个 Vulkan 扩展与 `vkray` 探针，见 D3D12 高级 › [光线追踪](../d3d12/advanced/raytracing/README.md)的 Vulkan 一侧。
光追管线（管线对象、着色器组、三种 `vkCmdTraceRays*` 派发、递归与可调用着色器、管线库）写在[光追管线](../d3d12/advanced/raytracing/design.md#D12-ADV-RT-RTP%20光追管线)一节。

## 下级模块

<!-- docs-tree:begin -->
- [Vulkan 命令执行](commands/README.md)（`VK-CMD`）
- [Vulkan 设备与内存](device-memory/README.md)（`VK-DEV`）
- [几何、细分与流输出](gs-tess-so/README.md)（`VK-GTS`）
- [光栅化补齐](raster/README.md)（`VK-RAST`）
- [Vulkan 窗口显示与应用验证](wsi/README.md)（`VK-WSI`）
<!-- docs-tree:end -->
