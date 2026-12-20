---
id: D12-LOAD
title: 加载与设备
paths:
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_tables.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - umdfwd/d3d12shim.c
  - mesa:src/gallium/targets/d3d10umd/d3d10.def.in
---
# 加载与设备

本模块实现 D3D12 运行时调用的用户态 DDI，把 D3D12 的命令列表、资源与描述符翻成 Mali-G610 的命令流。
前端已实现打开适配器、版本协商、适配器能力的 45 类回答（连同已移到视频能力的 4 类共 49 类）、四张必需的 DDI 表、设备创建销毁、命令列表、资源、描述符与着色器。

## 职责

- 导出 `OpenAdapter12`，回答版本协商与能力查询。
- 实现设备核心、命令列表、命令队列与 DXGI 四张必需的 DDI 表。
- 把描述符堆、根签名与资源映射到 Valhall 的资源表与 FAU。
- 把 DXIL 与 DXBC 着色器翻成 NIR，交给 Mali 编译器。

## 边界

| 不管什么 | 归谁 |
|---|---|
| D3D10、D3D11 的 DDI | [D3D 用户态驱动](../../d3d-umd/README.md) |
| 垫片的公共代码与通用构建脚本（D3D12 垫片用同一套） | [转发 DLL 与多架构](../../d3d-umd/loading/forwarder/README.md) |
| NIR 到 Mali 指令 | [Mali 编译器](../../umd-common/shader-compiler/compiler/README.md) |
| 分配、GPU 地址、提交在内核里的处理 | [GPU 内核驱动](../../kmd/README.md) |
| 机器学习算子 | [DirectML](../system-layers/directml/README.md)，系统组件 |

## 代码位置

- 前端在 mesa 的 `src/panfrost/d3d12/`：`d3d12_adapter.c` 是导出入口与适配器函数表，`d3d12_caps.c` 回答能力，`d3d12_ddi_tables.c` 与桩填十张表，`d3d12_device.c` 建删设备。各文件的职责见对应小模块的 `README.md`。D3D12 垫片在 `umdfwd/d3d12shim.c`，已实现，见[构建与装载](build-load/README.md)。
- D3D 用户态驱动的导出表（`d3d10.def.in`）是 `OpenAdapter`、`OpenAdapter10`、`OpenAdapter10_2` 与 `D3DKMT*`，没有 `OpenAdapter12`。D3D12 用户态驱动是单独的 DLL，经自己的 ARM64X 垫片注册为 `UserModeDriverName` 的第 4 项，见[构建与装载](build-load/README.md)。

## 装载与建设备的次序

D3D12 运行时在一个适配器上建设备时，按下表次序调用本驱动 [SDK: um/d3d12umddi.h:2604-2694]。第 1～4 步与第 6、7 步是开发板实测，见[适配器入口的 platform.md](adapter/platform.md)；`pfnGetOptionalDDITables` 与 `pfnFillDDITable` 在建设备中的位置尚未在开发板上观察到，电脑上的模拟运行时按第 5 步放在能力查询与版本协商之后（[单测框架](../testing/unit-harness/README.md)）。

| 次序 | 调用 | 负责的小模块 |
|---|---|---|
| 1 | 查询 `UserModeDriverName` 第 4 项，装载 `rk3588gpu_umd12.dll` 与对应架构的实体 | 构建与装载 |
| 2 | `OpenAdapter12`：先判开关与拒绝名单，再建立适配器对象 | 开关与放行；适配器入口 |
| 3 | `pfnGetCaps`：先 `Type=1074`（8 字节），再 `Type=1007`（4 字节） | 能力回答 |
| 4 | `pfnGetSupportedVersions`：先取个数，再取数组（1 个，`0x000C0050006E0000`） | 版本协商 |
| 5 | `pfnGetOptionalDDITables`（回 0 张）、`pfnFillDDITable`（填四张必需的 DDI 表） | 函数表与未实现项 |
| 6 | `pfnCalcPrivateDeviceSize`（`Flags=0`）、`pfnCreateDevice`（`Interface=0xC0050`、`Version=0x6E0000`、`Flags=0`） | 设备创建与销毁 |
| 7 | `pfnCloseAdapter` | 适配器入口 |
| 8 | `pfnDestroyDevice`：可能先于或后于 `pfnCloseAdapter`，设备对象建好后不解引用适配器 | 设备创建与销毁 |

## 共用规则

- 开关判定排在一切回调访问之前：被拒绝的进程里，本驱动不调用运行时的任何回调。
- 函数表与适配器函数表里不留空项。适配器函数表的 8 项都已实现，见[适配器入口的设计](adapter/design.md#适配器函数的实现)。函数表里尚未实现的项是类型正确的桩，返回本函数类型的失败值，并按"只写一次再计数"写出函数名与关键参数，见[函数表与未实现项的设计](ddi-tables/design.md#桩的返回值)。
- 返回"不支持""拒绝""参数无效"一类结果时，日志写出对象、字段与取值。日志的文件、开关与格式见[日志](logging/README.md)。

### 返回码按失败的性质给

D3D12 DDI 里 `OpenAdapter12`、`pfnCreateDevice` 一类入口多数只写"Returns HRESULT"，没有规定失败时回哪个码。本模块的约定：

| 失败的性质 | 返回码 | 出处 |
|---|---|---|
| 调用方给的参数不合法（空指针、版本不在报告的表里、`pReserveRanges` 为空而条数非 0） | `E_INVALIDARG` | [设备创建的设计](device/design.md#校验) |
| 这一档构建没有相应的后端、按开关与名单拒绝打开 | `E_FAIL`（拒绝行由放行门写） | [开关与放行](policy/README.md) |
| 主机内存不足（适配器对象、保留地址范围的副本、命令列表与查询堆等） | `E_OUTOFMEMORY` | [适配器入口的设计](adapter/design.md) |
| 运行时要求留空的 GPU 地址没有占住 | `E_INVALIDARG`（建设备失败） | [设备创建的设计](device/design.md#创建流程) 第 10 步 |
| 后端交回的 HRESULT 是失败值（`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，其余折算成 `E_FAIL`） | 原样交回 | [内部设备](../backend/device-mode/design.md) |

- 例外一处：`pfnOpenHeapAndResource`（打开运行时已打开的堆与资源，[既有的堆](../memory/existing-heaps/README.md)）**只能**回 `S_OK` 或 `E_OUTOFMEMORY`。运行时对这个入口只把这两个码原样交回应用，其余返回值（含 `E_INVALIDARG`）都调 `RemoveDevice`，应用拿到 `DXGI_ERROR_DEVICE_REMOVED`。依据是对 `D3D12Core.dll` 10.0.26100.9457 的 `CResource::FinalConstruct` 与 `CDevice::ProcessDriverErrors` 的反汇编，见[共享资源的设计](../sharing/shared-resources/design.md)。因此这一处的失败性质由拒绝行区分，不由返回码区分；按性质给码的旧写法已被这条依据推翻。


## 依赖

- 依赖：GPU 内核驱动的显存管理与调度；kmod Windows 后端的运行时回调传输；Vulkan 驱动（PanVK）的命令流、描述符与着色器编译代码；Mali 着色器编译。
- 被依赖：DirectML、OpenCLOn12、D3D9On12、D3D11On12、浏览器 WebGPU（都是系统或第三方组件）。

## DDI 的规模

| 项 | 内容 | 依据 |
|---|---|---|
| 头文件 | `d3d12umddi.h` 共 19,031 行；接口 12.x，副版本 10 到 80，最新构建号 0110 | `[SDK: um/d3d12umddi.h:38-50、:10148-10152、:13657]` |
| 入口 | `PFND3D12DDI_OPENADAPTER` 填 8 个适配器函数 | `[SDK: um/d3d12umddi.h:2674-2694]` |
| 导出名 | `OpenAdapter12`。厂商 DLL 的崩溃栈与微软示例驱动的导出都是这个名字 | `[网页: https://issuetracker.unity3d.com/issues/dx12-editor-crashes-on-openadapter12-when-exiting-play-mode]` `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:525]` |
| 装载哪个文件 | 运行时取 `UserModeDriverName` 的第 4 项（`KMTUMDVERSION_DX12`） | `[SDK: shared/d3dkmthk.h:1830-1839]`；见[构建与装载的外部规则](build-load/platform.md) |
| 设备核心表 | 最早一版 89 个函数，0109 版 124 个 | `[SDK: um/d3d12umddi.h:3060-3176、:13451-13616]` |
| 命令列表表 | 最早一版 51 个，0108 版 75 个 | `[SDK: um/d3d12umddi.h:2999-3057、:13303-13388]` |
| 命令队列表 | 5 个 | `[SDK: um/d3d12umddi.h:2729-2738]` |
| 能力查询 | 89 个类型值 | `[SDK: um/d3d12umddi.h:94-150]` |
| 可选表 | 视频、内容保护、元命令、渲染通道、状态对象、着色器缓存回调、降级支持 | `[SDK: um/d3d12umddi.h:2488-2516]` |

必须回答的能力：
- `3DPIPELINESUPPORT`：只报最高一级，取值 `1_0_GENERIC`、`1_0_CORE`、`11_0` 到 `12_2` `[SDK: um/d3d12umddi.h:2922-2933]`。
- `SHADER` 与 `0011_SHADER_MODELS`：精度、双精度、最高着色器模型 `[SDK: um/d3d12umddi.h:2906-2914、:3478-3500]`。
- `D3D12_OPTIONS`：资源绑定层级、平铺资源层级、资源堆层级 `[SDK: um/d3d12umddi.h:740-749]`。
- `GPUVA_CAPS`：每资源地址位数 `[SDK: um/d3d12umddi.h:250-257]`。
- `MEMORY_ARCHITECTURE`、`ARCHITECTURE_INFO`：UMA、是否分块延迟渲染 `[SDK: um/d3d12umddi.h:152-163、:2916-2920]`。
- `0033_ADAPTER_COMPUTE_ONLY`：是否只计算 `[SDK: um/d3d12umddi.h:123]`。
- 描述符大小由驱动定（`GetDescriptorSizeInBytes`）`[SDK: um/d3d12umddi.h:1925、:3121]`。

## 对 GPU 内核驱动的要求

| 要求 | 本项目现状 | 依据 |
|---|---|---|
| WDDM 2.0 以上 | `RkgQaiDriverCaps` 按接口级别报告 WDDM 2.7、2.9、3.0、3.1 或 3.2；缺省构建报 3.0 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/directx-12-getting-started]` |
| GPU 虚拟地址（GpuMmu 或 IoMmu） | `RkgQaiDriverCaps` 报 GpuMmu；`RkgQaiGpuMmuCaps` 报 48 位、4 级页表；`RKG_QAI_INTERNAL_VA_START` 把 2^47 以上留给内核对象 | — |
| WDDM 2.0 的 D3D 用户态驱动回调：驻留、驱逐、GPU 地址、虚拟上下文、提交、GPU 侧栅栏 | D3D 用户态驱动与 Vulkan 驱动已在用，见 [设备与显存](../../umd-common/kmod-win/device-memory/README.md) | `[SDK: um/d3dumddi.h:4534-4556]` |
| 监视栅栏；软件调度下 GPU 侧 Signal、Wait 由 dxgkrnl 处理 | GPU 内核驱动只报 `DMA_COMPLETED` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/context-monitoring]`；见 [dxgkrnl 的调度](../../external/dxgkrnl/scheduling.md) |
| 硬件调度、原生栅栏 | 可选；未实现 | `[网页: https://devblogs.microsoft.com/directx/hardware-accelerated-gpu-scheduling/]` |
| 复制、计算、直接三类队列 | 只有节点 0，`ddi.c` 只接受节点 0；三类队列只能建在同一节点的不同上下文上，不并行 `[推断]` | — |
| 显存预算 | 第 1 段是 256 MiB 的 aperture 段（`qai.c` 的 `RKG_QAI_APERTURE_SIZE`）；D3D12 报的预算可能偏小，未验证 | — |

- 结论：D3D12 不要求改 GPU 内核驱动 `[推断]`。

## 功能等级与 Mali-G610 的缺口

D3D12 图形最低是功能等级 11_0 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-feature-levels]`。

| 11_0 的要求 | Mali-G610 与 PanVK | 依据 |
|---|---|---|
| 几何着色器、外壳与域着色器、流输出 | 硬件没有专用单元；PanVK 在架构 10 且打开 `RK_VK_GS` 时用几何着色器与计算派发模拟，D3D12 侧报支持 | 见[几何、细分与流输出接线](../gs-tess-so/README.md)（`D12-GTS`） |
| 16 个视口 | PanVK 在几何模拟打开时报 16 个；D3D12 侧按内部设备的多视口能力截到 16 | `[SDK: um/d3d12.h:1418]`；见[多视口与裁剪距离](../gs-tess-so/viewports-clip/README.md) |
| 8 个裁剪或剔除距离 | 经几何模拟路径生效，PanVK 报告后可用 | `[SDK: um/d3d12.h:645]`；见[多视口与裁剪距离](../gs-tess-so/viewports-clip/README.md) |
| 管线统计查询 | 核心 11 个计数器已接上，另支持任务与网格两位 | 见[管线统计查询](../../vulkan/gs-tess-so/pipeline-stats/README.md)（`VK-GTS-STATS`） |
| BC1～BC7 | PanVK 按硬件的纹理特性寄存器报 | — |
| 计算着色器、可读写资源 | PanVK 的能力表报有 | — |

- Asahi 的 Vulkan 驱动用 `src/poly` 报出几何、细分与流输出，可作 PanVK 的样板 `[参考: mesa/src/mesa-26.0.8/src/asahi/vulkan/hk_physical_device.c:236-237、:621]`。
- 核心级（只计算）只要绑定层级 1、64 个 UAV、不要采样器，运行时把 SM 5.x 转成 DXIL `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/core-feature-levels]`。

## 描述符模型在 Valhall 上

| 事实 | 依据 |
|---|---|
| 资源句柄 = 表号（小于 64）左移 24 位 + 表内下标（小于 2^24） | `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_compiler.h:401-408]` |
| PanVK：硬件有 16 个描述符集合，自用 9 个；每类描述符硬件上限 2^24，PanVK 报 2^20 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_descriptor_set_layout.h:58-66]` |
| PanVK 每个描述符 32 字节；Valhall 上报可变类型描述符 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_descriptor_set_layout.h:22]`；`panvk_vX_physical_device.c` 的能力表 |
| 推常量放在 FAU，上限 256 字节 | `panvk_vX_physical_device.c` 的能力表 |
| 存储缓冲降成全局地址访问 | `panvk_vX_physical_device.c` 的能力表 |
| D3D12 的上限：着色器可见堆 1,000,000，采样器堆 2048，根签名 64 个双字 | `[SDK: um/d3d12.h:1112-1118]` |
| 绑定层级 2：SRV 整堆、UAV 64、采样器 2048；层级 3 全部整堆 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support]` |

- 推论 `[推断]`：整个堆作一个资源表绑定，描述符表只传堆内偏移；层级 2 与 3 的个数硬件都够。

## 着色器字节码

- DXIL 是 LLVM 3.7 位码 `[网页: https://raw.githubusercontent.com/microsoft/DirectXShaderCompiler/main/docs/DXIL.rst]`。mesa 只有写 DXIL 的代码，没有读 DXIL 的代码 `[参考: mesa/src/mesa-26.0.8/src/microsoft/compiler/nir_to_dxil.c]`。
- 图形级 DDI 带 DXBC 的签名项 `[SDK: um/d3d12umddi.h:2069-2085]`。开发板实测：`11_0` 普通级设备上运行时同样把 SM 5.x 的 DXBC 转成 DXIL 再交，建设备时加载 `dxilconv.dll`（[DXBC 容器与签名的 platform.md](../gfx-shaders/dxbc-container/platform.md)）。
- GLOn12、OpenCLOn12 只发 DXIL `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_compiler.cpp:133-140]`。

| 候选 | 方向 | 许可证 | 依据 |
|---|---|---|---|
| dxil-spirv | DXIL → SPIR-V，自带精简 LLVM 子集 | MIT | `[网页: https://github.com/HansKristian-Work/dxil-spirv]` |
| dxbc-spirv | SM 5.1 及更早的 DXBC → SPIR-V | MIT | `[网页: https://github.com/doitsujin/dxbc-spirv]` |
| vkd3d-shader | DXBC、DXIL → SPIR-V | LGPL-2.1+ | `[网页: https://sources.debian.org/src/vkd3d/2.1+ds-1/README/]` |
| vkd3d-proton | D3D12 应用接口建在 Vulkan 上；原生 Windows 构建只用于测试 | LGPL-2.1 | `[网页: https://raw.githubusercontent.com/HansKristian-Work/vkd3d-proton/master/README.md]` |
| 微软 compute-only-sample 的 `cosumd12` | MCDM 示例驱动的 D3D12 用户态驱动 | MIT | `[网页: https://github.com/microsoft/graphics-driver-samples]` |

- MIT 可以并入本项目；LGPL 只能作独立 DLL 随源码分发 `[推断]`。

## 价值相关的外部事实

| 使用者 | 对 D3D12 的要求 | 依据 |
|---|---|---|
| Chrome、Edge 的 WebGPU | Windows 上只用 D3D12；厂商名单只放行 AMD、Intel、微软、NVIDIA（Qualcomm 另开），其余要 `--enable-unsafe-webgpu` | `[网页: https://chromium.googlesource.com/chromium/src/+/main/gpu/config/webgpu_blocklist_impl.cc]` |
| Dawn 的 D3D12 后端 | 11_1，或 11_0 加绑定层级 2；SM 5.1 起 | `[网页: https://dawn.googlesource.com/dawn/+/refs/heads/main/docs/support.md]` |
| Firefox 的 WebGPU | wgpu 的 D3D12 后端，拒绝绑定层级 1 | `[网页: https://raw.githubusercontent.com/gfx-rs/wgpu/trunk/wgpu-hal/src/dx12/adapter.rs]` |
| Godot 4.6 | 新工程缺省 `d3d12`，与 Vulkan 互为回退 | `[网页: https://docs.godotengine.org/en/stable/classes/class_projectsettings.html]` |
| PIX | 只抓 D3D12，有 ARM64 原生版 | `[网页: https://devblogs.microsoft.com/pix/pix-2205-24/]` |

## 下级模块

<!-- docs-tree:begin -->
- [适配器入口](adapter/README.md)（`D12-LOAD-ADPT`）：导出 OpenAdapter12，填适配器函数，读一次内核驱动的适配器私有信息。
- [版本协商](versions/README.md)（`D12-LOAD-VER`）：回答支持的 DDI 版本，记下运行时的选择。
- [能力回答](caps/README.md)（`D12-LOAD-CAPS`）：GetCaps 回答适配器能力的 45 类，含核心级的回答；头文件注明已移到视频能力的 4 类回 `E_NOTIMPL`，视频能力经设备的视频函数表查询，不在本模块。
- [功能等级 11_1 的自查与上报](feature-level-11-1/README.md)（`D12-LOAD-FL111`）：逐项核对功能等级 11_1 的必需能力与运行时对 11_1 的核对（无输出渲染的采样数等），全部满足时 1007 与 1074 报 11_1。
- [函数表与未实现项](ddi-tables/README.md)（`D12-LOAD-DDI`）：填设备核心、命令列表、命令队列、DXGI、扩展特性与视频五张表共十张表；未实现项有类型正确的桩，记一次后计数。
- [设备创建与销毁](device/README.md)（`D12-LOAD-DEV`）：建删设备，保存内核回调与核心层回调，记下运行时要求预留的地址范围。
- [开关与放行](policy/README.md)（`D12-LOAD-POL`）：D3D12 总开关；复用 D3D 用户态驱动的放行判定，拒绝时写原因。
- [日志](logging/README.md)（`D12-LOAD-LOG`）：每进程日志文件、详细开关、DDI 入口跟踪。
- [构建与装载](build-load/README.md)（`D12-LOAD-BUILD`）：DLL 目标与导出表；单独的 ARM64X 垫片注册为 UserModeDriverName 第 4 项；打包与 INF。
- [后台处理](background/README.md)（`D12-LOAD-BGP`）：SetBackgroundProcessingMode 与 QueueProcessingWork 回调：后台重编着色器与优化管线状态。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| DDI | 驱动接口。D3D12 运行时经它调用户态驱动。 |
| 资源绑定层级 | D3D12 对描述符个数与可见范围的分档（层级 1、2、3）。 |
| 描述符堆 | 存放资源描述符的一块内存，着色器按下标访问。 |
| 根签名 | 着色器参数的布局：根常量、根描述符、描述符表。 |
| FAU | Valhall 着色器的快速常量通道。 |
| DXBC、DXIL | D3D 着色器字节码。DXBC 到 SM 5.1，DXIL 是 SM 6.x。 |
