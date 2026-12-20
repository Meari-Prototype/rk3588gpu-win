---
id: CMP
title: 计算接口
paths: []
---
# 计算接口

本大模块收在 GPU 上做通用计算的接口：OpenCL，以及在 Vulkan 驱动上运行的 AI 推理框架。这里写六个中模块怎么分、边界在哪里，以及两份各中模块都要用的共用事实：GPU 的算力与带宽、计算接口的注册规则。

六个中模块按一条链和一个旁支分。链是 OpenCL：先有工具与构建档，才有 rusticl 的 Windows 产物；产物要注册进系统并做成各架构装得进的形态；之后再谈实现报告哪些能力、与其他接口共享哪些资源；最后由测试与一致性判定整条链是否成立。旁支是 AI 推理验证，不经 OpenCL，框架直接调 Vulkan 驱动。

## 六个中模块怎样配合

1. [OpenCL 构建](opencl-build/README.md)（`CMP-BLD`）：交叉编译要用的工具、库与 mesa 的 OpenCL 档。电脑上的工作，不上板。
2. [rusticl Windows 移植](rusticl-win/README.md)（`CMP-RCL`）：POSIX 设施收口、设备探测、panfrost 计算能力、DLL 导出与上游修复回移。产出 `RusticlOpenCL.dll`。
3. [OpenCL 注册与多架构](opencl-reg/README.md)（`CMP-REG`）：注册值写在哪里、x64 与 x86 进程怎样加载、产物怎样进驱动包。
4. [OpenCL 功能与互操作](opencl-features/README.md)（`CMP-FEAT`）：实现的扩展与能力，以及与 D3D11、Vulkan 的资源共享。
5. [OpenCL 测试与一致性](opencl-testing/README.md)（`CMP-CTS`）：clprobe、一致性测试集、回归与实际程序。
6. [AI 推理验证](ai-inference/README.md)（`CMP-AI`）：llama.cpp、ncnn 等框架在本项目的 Vulkan 驱动上运行，并把暴露的问题移交到 Vulkan 驱动。

## 共用什么

| 共用的事实 | 内容 | 写在哪 |
|---|---|---|
| 算力与带宽 | 着色器核数、子组宽、频率档位、FP32 与 FP16 峰值、内存与带宽 | 本文[算力与带宽](#算力与带宽) |
| 注册规则 | 加载器按适配器软件键找驱动；只计算适配器要由安装脚本写 Khronos 全局键 | 本文[计算接口的注册规则](#计算接口的注册规则) |
| 加载器的查找来源 | 环境变量、D3DKMT、设备管理器、应用包、全局键，以及排序与去重 | [OpenCL 构建 › 工具链](opencl-build/toolchain/README.md)（`CMP-BLD-TOOL`） |
| 设备的能力上限 | 每组 1024 线程、共享内存 32768 字节，与 Vulkan 驱动报告的上限对齐 | [rusticl Windows 移植 › panfrost 计算能力](rusticl-win/panfrost-caps/README.md)（`CMP-RCL-PCAPS`） |
| 板上的设备属性 | `Mali-G610 MC4` 的 Vulkan 版本、子组能力、内存与队列 | [AI 推理验证](ai-inference/README.md)（`CMP-AI`） |
| 判据的末行 | `RESULT pass=<n> fail=<n> exit=<n>`，电脑上整链自测的判据 | [OpenCL 测试与一致性](opencl-testing/README.md)（`CMP-CTS`） |

## 边界

| 不管什么 | 归谁 |
|---|---|
| GPU 地址管理、任务提交、着色器编译后端 | 用户态公共层（`UMC`）与 GPU 内核驱动（`KMD`） |
| Vulkan 扩展、计算派发、显存分配 | Vulkan 驱动（`VK`） |
| D3D 资源的创建、格式与跨进程共享 | D3D 用户态驱动（`D3D`） |
| 驱动包怎么组、怎么装 | 安装与发布（`INS`） |
| NPU | 不属于本驱动，事实见本文的[相关硬件](#相关硬件)一节 |

## 两条路到 GPU

| 路线 | 怎么到达 GPU | 依据 |
|---|---|---|
| [OpenCL](opencl-build/README.md) | 候选一：mesa 的 rusticl 建在 gallium panfrost 上，与 D3D 用户态驱动共用后端。候选二：clvk 建在 Vulkan 驱动上。本项目选候选一，Windows 档的 meson 参数见 `src/gallium/targets/rusticl/meson.build` | clvk 的说明 `[网页: https://github.com/kpet/clvk]` |
| [Vulkan 上的 AI 推理](ai-inference/README.md) | 推理框架直接调 Vulkan 驱动，不经别的层 | llama.cpp 的 Vulkan 后端 `[网页: https://raw.githubusercontent.com/ggml-org/llama.cpp/master/ggml/src/ggml-vulkan/ggml-vulkan.cpp]` |

- 两条路最终都经 kmod Windows 后端的 D3DKMT 传输提交到同一个 GPU，提交在 `pan_wddm_kmod_submit.c`，接口声明在 `src/panfrost/lib/kmod/pan_wddm_kmod.h`。
- gallium panfrost 能脱离 D3D 运行时、用 D3DKMT 传输独立建屏，开发板实测通过。程序是 gallium 的 `galsmoke`（`mesa/src/mesa-26.0.8/src/gallium/targets/galsmoke/galsmoke.c`），建屏后清屏为预期的颜色。

## 算力与带宽

| 项 | 值 | 依据 |
|---|---|---|
| 着色器核 | 4 个（`shader_present` = `0x50005`） | [Mali-G610 的板上信息](../external/mali-g610/board.md) |
| 每核着色单元 | 64 | `[网页: https://en.wikipedia.org/wiki/Mali_(processor)]` |
| 子组宽 | 16 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_compiler.h:365-368]` |
| Windows 下频率 | 缺省 594 MHz，可选 750 MHz | [GPU 内核驱动的时钟测试记录](../kmd/hw-access/power-clock/testing.md) |
| 1000 MHz 档 | 要 850 mV；Windows 下调不了电压，750 mV 只够 800 MHz | [Mali-G610 的频率与电压档位](../external/mali-g610/power-clock.md) |
| FP32 峰值 | 4 × 64 × 2 × 频率：594 MHz 约 304 GFLOPS，750 MHz 约 384，1000 MHz 约 512 | `[推断]` |
| FP16 峰值 | 约为 FP32 的两倍 | `[推断]` |
| 矩阵单元 | 没有。矩阵乘指令从 Valhall 第四代（G715、G615）起才有 | `[网页: https://en.wikipedia.org/wiki/Mali_(processor)]` |
| 内存 | 12 GB LPDDR5，64 位；DDR 初始化后停在 2400 MHz 档 | 开发板实测 |
| 带宽峰值 | 约 38.4 GB/s，CPU 与 GPU 共用。打印的 2400 MHz 按数据率的一半计，即 4800 MT/s，64 位总线每次 8 字节 | `[推断]` |
| CPU 对照 | 4 × A76 2.4 GHz + 4 × A55；A76 四核 FP32 峰值约 154 GFLOPS | `[参考: radxa-docs/docs/rock5/rock5t/getting-started/introduction.md:75][推断]` |

- 生成式模型每出一个 token 要把权重读一遍，速度上限约等于带宽除以权重大小。CPU 与 GPU 读同一块内存，这个上限相同 `[推断]`。
- GPU 的好处在算力受限的阶段（预填充、卷积网络）和让 CPU 空出来 `[推断]`。

## 计算接口的注册规则

| 规则 | 内容 | 依据 |
|---|---|---|
| 按适配器注册 | OpenCL 与 Vulkan 的加载器都从适配器软件键读驱动路径，INF 用 `HKR` 写 | `[网页: https://raw.githubusercontent.com/KhronosGroup/OpenCL-ICD-Loader/main/loader/windows/icd_windows_hkr.c]`；值的写法见[外部应用与 dwm](../external/apps-dwm/README.md) |
| 只计算适配器 | `D3DKMTEnumAdapters2` 不列它（开发板实测），它也不在显示类；加载器按适配器找不到它 | `driver/rk3588gpu-mcdm.inf` 里它的类是 `ComputeAccelerator`，不是显示类；`panvk_instance.c` 的 `panvk_enumerate_physical_devices_win` 经 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_enumerate_adapters` 枚举，后者调到 `pan_wddm_xport_kmt.c` 的 `kmt_enum_adapters`，由它用 `D3DKMTEnumAdapters3` 加 `IncludeComputeOnly` 才列出它 |
| 只计算变体的退路 | 写 Khronos 的全局键：Vulkan 是 `HKLM\SOFTWARE\Khronos\Vulkan\Drivers`，OpenCL 是 `HKLM\SOFTWARE\Khronos\OpenCL\Vendors` | [首次安装](../install/setup/first-install/README.md)；加载器读全局键的规则见 `[网页: https://raw.githubusercontent.com/KhronosGroup/OpenCL-ICD-Loader/main/README.md]` |
| 本项目驱动自己的枚举 | Vulkan 驱动枚举适配器时带 `IncludeComputeOnly`，两个变体都能识别 | `panvk_instance.c` 的 `panvk_enumerate_physical_devices_win` 逐个适配器建一个虚拟设备；`IncludeComputeOnly` 设在 `pan_wddm_xport_kmt.c` 的 `kmt_enum_adapters` |

值写在哪个 INF、迁移的步骤见[图形接口注册迁移](../install/package/api-registration/README.md)。

## 相关硬件

RK3588 另有一个 NPU。它不属于 GPU，本驱动不管它；这里只记调研到的事实。

| 项 | 内容 | 依据 |
|---|---|---|
| 核与寄存器 | 3 个 `rockchip,rk3588-rknn-core`，基址 `0xfdab0000`、`0xfdac0000`、`0xfdad0000`，每核 `pc`、`cna`、`core` 三块 4 KiB | `[参考: linux/dts/rk3588-base.dtsi:1153-1158、:1184-1188、:1214-1218]` |
| 中断与 IOMMU | SPI 110～112，每核一个；每核一个 Rockchip IOMMU，不是 Mali 的 MMU | `[参考: linux/dts/rk3588-base.dtsi:1159、:1172-1182、:1203-1212、:1233-1242]` |
| 电源、时钟、供电 | 电源域 `NPUTOP`、`NPU1`、`NPU2`；`SCMI_CLK_NPU` 200 MHz；独立供电 `vdd_npu_s0` | `[参考: linux/dts/rk3588-base.dtsi:853-886、:1163-1164]` |
| 算力 | 6 TOPS；INT4、INT8、INT16、FP16、BF16、TF32 | `[参考: radxa-docs/docs/rock5/rock5t/getting-started/introduction.md:84]` |
| Windows 下 | 固件 ACPI 表没有 NPU 设备，Windows 枚举不到 | 开发板实测 |
| Linux 下 | 开发板实测：Armbian 用厂商 `rknpu 0.9.8`；上游 Linux 6.18 起有 `accel/rocket` | 上游的接入见 `[网页: https://www.phoronix.com/news/Rockchip-NPU-Linux-Mesa]` |
| mesa 的用户态 | gallium `rocket` 驱动加 `teflon`（TensorFlow Lite 外部委托），MIT；只用 DRM accel 接口；放到 NPU 上的只有按张量量化的卷积和加法 | `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/rocket/rkt_device.c:1-11；rkt_ml.c:254-290；docs/teflon.rst:4、:18-20]` |
| 上游内核驱动 | GPL-2.0-only，只能参考，不能并入本项目 | `[网页: https://gbmc.googlesource.com/linux/+/refs/heads/linux-rolling-lts/Documentation/accel/rocket/index.rst]` |
| Windows 的驱动模型 | MCDM：WDDM 的只计算子集，要 MMU，引擎要能抢占；驱动在 INF 里报 DXCore 硬件类型 NPU；没有 D3D 用户态驱动的 NPU 也能被列出 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/mcdm-architecture；https://learn.microsoft.com/en-us/windows/win32/dxcore/dxcore-adapter-attribute-guids]`；MCDM 的定义另见 WDK 头文件 `shared/d3dkmddi.h`，本次未核对行号 `[推断]` |
| Windows 的应用接口 | Windows ML 的执行提供程序只有 AMD、NVIDIA、Intel、Qualcomm 与实验性 WebGPU | `[网页: https://learn.microsoft.com/en-us/windows/ai/new-windows-ml/supported-execution-providers]` |

- 本项目的只计算变体是 GPU 驱动的另一种编法，管的仍是 Mali-G610，不是 NPU 驱动。它的注册写在 `driver/rk3588gpu-mcdm.inf`。
- 参考数字（Linux）：mesa teflon 运行 MobileNet V1 约 18 ms `[参考: mesa/src/mesa-26.0.8/docs/teflon.rst:32-38]`；厂商 RKNN 运行 ResNet18 INT8 约 4.09 ms `[网页: https://tinycomputers.io/posts/rockchip-rk3588-npu-benchmarks.html]`。

## 下级模块

<!-- docs-tree:begin -->
- [AI 推理验证](ai-inference/README.md)（`CMP-AI`）
- [OpenCL 构建](opencl-build/README.md)（`CMP-BLD`）
- [OpenCL 功能与互操作](opencl-features/README.md)（`CMP-FEAT`）
- [OpenCL 注册与多架构](opencl-reg/README.md)（`CMP-REG`）
- [OpenCL 测试与一致性](opencl-testing/README.md)（`CMP-CTS`）
- [rusticl Windows 移植](rusticl-win/README.md)（`CMP-RCL`）
<!-- docs-tree:end -->

## 术语

| 术语 | 含义 |
|---|---|
| ICD | 可安装客户端驱动（Installable Client Driver）。加载器按注册信息找到并加载它 |
| ICD 加载器 | Khronos 提供的 `OpenCL.dll`，按注册信息找出全部 ICD 并把调用分派到它们 |
| MCDM | 微软计算驱动模型（Microsoft Compute Driver Model），只计算设备用的 WDDM 子集 |
| NPU | 神经网络处理器 |
| TOPS | 每秒万亿次运算，NPU 按 INT8 计 |
| 预填充 | 大模型处理输入提示词的阶段，算力受限 |
