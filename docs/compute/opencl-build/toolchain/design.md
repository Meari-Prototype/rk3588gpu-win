# 工具链的设计

- 文档号：`CMP-BLD-TOOL`。

本文件写选用哪种 OpenCL ICD 的背景、Khronos ICD 加载器怎样找到驱动、对本项目的含义，以及候选实现与设计选择。

## 概述

给 Mali-G610 上的 OpenCL 程序提供一个 ICD，需要一个能列出平台与设备、编译并执行 OpenCL C 与 SPIR-V 内核的实现，再把它注册到 ICD 加载器能找到的位置。

起点条件：

- 驱动包不含 OpenCL ICD；GPU 的 INF 软件键（`driver/rk3588gpu.inf`）没有 OpenCL 值。
- mesa 的 Vulkan 档（`mesa/build.ps1`）关掉 LLVM，没有 rusticl，也没有 OpenCL C 编译器。
- 电脑上已备齐编 rusticl 的 ARM64 版要用的工具链；rusticl 本身在[构建档](../profile/README.md)（CMP-BLD-PROF）里编。
- 静态链接 `OpenCL.dll` 的程序缺该 DLL 时启动失败；动态加载的退回 CPU；装了微软兼容包时只剩 WARP 软件设备。[推断]

## ICD 加载器怎样找驱动

Khronos 的 ICD 加载器（`OpenCL.dll`，Apache-2.0）按下表顺序收集驱动。源码见 `KhronosGroup/OpenCL-ICD-Loader` 的 `loader/windows/`。

| # | 来源 | 做法 | 依据 |
|---|---|---|---|
| 1 | 环境变量 `OCL_ICD_FILENAMES` | 列出的 ICD 排在最前 | [网页: https://raw.githubusercontent.com/KhronosGroup/OpenCL-ICD-Loader/main/README.md] |
| 2 | D3DKMT | `D3DKMTEnumAdapters2` 枚举；用注册表查询（`ADAPTERKEY`，`TranslatePath`）读值；先 `REG_SZ` 后 `REG_MULTI_SZ`；记下 LUID | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/windows/icd_windows_dxgk.c] |
| 3 | 设备管理器 | 枚举显示类设备，打开软件键读值；读不到再找软件组件类的子设备；跳过已禁用、待重启的设备 | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/windows/icd_windows_hkr.c] |
| 4 | 应用包 | `Microsoft.D3DMappingLayers_8wekyb3d8bbwe` 下 `arm64\OpenCLOn12.dll` | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/windows/icd_windows_apppackage.c] |
| 5 | 全局键 | `HKLM\SOFTWARE\Khronos\OpenCL\Vendors`：值名是 DLL 全路径，`REG_DWORD` 0 | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/windows/icd_windows.c] |
| 6 | 排序与去重 | 有 LUID 的按 DXGI 适配器顺序，其余追加在后；同一 DLL 按库句柄去重 | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/windows/icd_windows.c；https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/icd.c] |

| 规则 | 内容 | 依据 |
|---|---|---|
| 值名 | 64 位加载器读 `OpenCLDriverName`；32 位加载器在 WOW64 下读 `OpenCLDriverNameWow` | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/windows/icd_windows_hkr.c] |
| ICD 的导出 | `clGetExtensionFunctionAddress`，经它给出 `clIcdGetPlatformIDsKHR`；平台要回答 `CL_PLATFORM_ICD_SUFFIX_KHR` | [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/icd.c] |
| `ADAPTERKEY` | 即驱动软件键 `Control\Class\{4d36e968-...}\<编号>` | [SDK: shared/d3dukmdt.h:2028-2035][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ne-d3dukmdt-_d3dddi_queryregistry_type] |
| `TranslatePath` | 只在虚拟机里生效；值要是 DriverStore 里的全路径 | [SDK: shared/d3dukmdt.h:2014-2026][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dddi_queryregistry_flags] |
| dxgkrnl | 不缓存 OpenCL 值，加载器每次直接读注册表。这是 dxgkrnl 的行为，收在外部组件文档 [外部应用与 dwm](../../../external/apps-dwm/README.md) | [推断] |

## 对本项目的含义

| 情况 | 结论 | 依据 |
|---|---|---|
| 普通变体 | 值写在 GPU 的 INF 软件键，用 `%13%` 全路径，与 Vulkan、OpenGL 的值同一段；第 2、3 条路径都能找到，只加载一次 | [推断] |
| HDMI 显示驱动 | 第 3 条路径能读到它的软件键；第 2 条路径能否读到未确认。值不写在这里 | [SDK: shared/d3dkmthk.h:2541-2544][推断] |
| 只计算变体 | 不在显示类，`D3DKMTEnumAdapters2` 也不列出它；第 2、3 条路径都找不到，要由安装脚本写第 5 条的全局键 | 见 `driver/rk3588gpu-mcdm.inf` 与 `src/panfrost/vulkan/panvk_instance.c` |
| x64 模拟进程 | 读 `OpenCLDriverName`，ICD 要做成 ARM64X 转发 DLL。规则见 [转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)（D3D-LOAD-FWD） | [推断] |
| 32 位 x86 进程 | 读 `OpenCLDriverNameWow`，要另编 x86 版 | [推断] |

## 候选实现

| 候选 | 是什么 | 许可证 | 要补什么 | 依据 |
|---|---|---|---|---|
| rusticl + gallium panfrost | mesa 的 OpenCL 前端，约 2.3 万行 Rust；Arm 用它在 Mali-G610 上通过 OpenCL 3.0 一致性测试（Linux、mesa `26.2.0-devel`） | MIT | 见下表 | [网页: https://www.khronos.org/conformance/adopters/conformant-products/opencl 第 474 号] |
| clvk + clspv | OpenCL 建在 Vulkan 上，内核由 clspv 编成 SPIR-V | 都是 Apache-2.0 | 在 Windows ARM64 上编 clvk 与 clspv（含 LLVM）；ARM64 未确认 | [网页: https://github.com/kpet/clvk；https://github.com/google/clspv] |
| OpenCLOn12 | OpenCL 1.2 建在 D3D12 上，由微软兼容包分发 | MIT | D3D12 用户态驱动至少到核心计算级 `D3D_FEATURE_LEVEL_1_0_CORE`，能运行着色器模型 6.0 起的 DXIL；运行时要 `DXIL.dll` | [网页: https://github.com/microsoft/OpenCLOn12；https://github.com/microsoft/OpenCLOn12/blob/main/src/openclon12/device.cpp][SDK: um/d3dcommon.h:96-97] |

rusticl 在 Windows 上要补的东西（路径省略前缀 `mesa/src/mesa-26.0.8/`）：

| 项 | 现状 | 要补什么 | 依据 |
|---|---|---|---|
| Rust 工具链 | 要 Rust ≥ 1.82、meson ≥ 1.7、bindgen ≥ 0.71.1 | `aarch64-pc-windows-msvc` 自 Rust 1.91 起是一级目标 | [参考: meson.build:801-823][网页: https://blog.rust-lang.org/2025-10-30/Rust-1.91.0/] |
| OpenCL C 编译 | rusticl 强制要 CLC，CLC 要 LLVM | LLVM、clang、libclc、SPIRV-LLVM-Translator、SPIRV-Tools 的 ARM64 静态库 | [参考: meson.build:896-905；docs/rusticl.rst:34-58] |
| 设备探测 | `pipe_loader_probe` 只有 DRM 与软件两种 | 加 wddm 设备：枚举 LUID，建 kmod 设备与 panfrost 屏 | 见 `src/gallium/auxiliary/pipe-loader/pipe_loader.c` 与 `src/gallium/frontends/rusticl/mesa/pipe/device.rs` |
| POSIX 头 | 绑定头含 `<dlfcn.h>`、`<unistd.h>`、`<sys/mman.h>` | `mesa/winshim/` 已有后两个，缺 `dlfcn.h` | [参考: src/gallium/frontends/rusticl/rusticl_libc_bindings.h:7-8；rusticl_system_bindings.h:8] |
| 系统级 SVM | 只在 Linux 与 FreeBSD 编译 | Windows 下不报 | 见 `src/gallium/frontends/rusticl/core/context.rs` |
| GL 共享、栅栏 fd | 用 `dlsym`、`close(fd)` | Windows 下关掉 | 见 `src/gallium/frontends/rusticl/core/gl.rs` 与 `mesa/pipe/fence.rs` |
| 导出与注册 | Linux 用版本脚本，ICD 文件装进 `/etc/OpenCL/vendors` | `.def` 导出，改由 INF 注册 | 见 `src/gallium/targets/rusticl/meson.build` |
| 缺省启用 | panfrost 不在可缺省启用的名单，要 `RUSTICL_ENABLE=panfrost` | meson 选项加 panfrost | [参考: meson.options:148-154；docs/rusticl.rst:9-12] |
| 每组线程 | gallium panfrost 报每组最多 256 线程；硬件支持 1024，Vulkan 驱动在板上报 1024 | 上调到 1024；D3D11 计算着色器也要这一处 | 见 `src/gallium/drivers/panfrost/pan_screen.c`（开发板实测） |

panfrost 上 rusticl 的扩展状态：`cl_khr_fp16` 已做，`cl_khr_fp64` 没做，`cl_khr_subgroups` 进行中，`cl_khr_d3d11_sharing` 没开始 [参考: docs/features.txt:798、840-841、858、888]。

clvk 对 Vulkan 驱动的要求：唯一必开的是 `VK_KHR_storage_buffer_storage_class`，其余缺少时只关闭对应功能。Vulkan 驱动报告了它查询的全部特性，只缺 `shaderFloat64` [网页: https://raw.githubusercontent.com/kpet/clvk/main/src/device.cpp][参考: src/panfrost/vulkan/panvk_vX_physical_device.c]。

## 依赖的原因

- 候选 rusticl 依赖 gallium panfrost 与 kmod 的 Windows 后端；候选 clvk 依赖 Vulkan 驱动；候选 OpenCLOn12 依赖 D3D12 用户态驱动。
- 本项目选 rusticl，因此本模块的产物（工具与库）服务于 [rusticl Windows 移植](../../rusticl-win/README.md)（CMP-RCL）；rusticl 与 panfrost 的 Windows 后端要能编译，本模块才能核对到可用的交叉环境。
- 被依赖：OpenCL 程序经 Khronos ICD 加载器（`OpenCL.dll`）使用本模块产出的 ICD。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用 rusticl + gallium panfrost | 当要在 Mali-G610 上运行 OpenCL 内核时，需要报告 GPU 设备：动态加载的程序在缺 ICD 时退回 CPU 设备，Mali-G610 不被使用。因此复用 mesa 已有的 panfrost 计算能力，用 rusticl 作 OpenCL 前端。 | 用 clvk：要另在 Windows ARM64 上编 clvk 与 clspv（含 LLVM），ARM64 未确认。用 OpenCLOn12：只报 OpenCL 1.2，且要 D3D12 用户态驱动先到核心计算级并运行 DXIL。 | Arm 用 rusticl 在 Mali-G610 通过 OpenCL 3.0 一致性测试 [网页: https://www.khronos.org/conformance/adopters/conformant-products/opencl] |
| OpenCL C 内核编译采用 CLC + SPIR-V | 当 rusticl 强制要 CLC 时，CLC 要 LLVM 与 libclc。因此交叉编译要备齐 LLVM、libclc、SPIRV-Tools 与 LLVMSPIRVLib。 | 不含 CLC、只支持预编译内核：rusticl 不接受。 | [参考: meson.build:896-905；docs/rusticl.rst:34-58] |
