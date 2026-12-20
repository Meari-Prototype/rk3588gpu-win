---
id: CMP-FEAT
title: OpenCL 功能与互操作
paths: []
---
# OpenCL 功能与互操作

本模块让 OpenCL 实现报告的能力同实际可用的相符，并让它在 Windows 上与其他接口共享 GPU 上的资源。五个小模块都不新增独立的驱动，改动落在 rusticl 与 gallium panfrost 的能力对账上。

分工与先后：[扩展](extensions/README.md)（`CMP-FEAT-EXT`）先说清实现报哪些项、不报哪些项。[D3D11 互操作](d3d11-sharing/README.md)（`CMP-FEAT-D3D11`）与[外部内存与同步](external/README.md)（`CMP-FEAT-EXTM`）都要求资源能以共享句柄的形式跨进程传到另一侧的驱动，因此排在扩展之后：先有可用的上下文与内存对象，再谈共享。[D3D9 媒体表面与 D3D10 共享](dx9-d3d10/README.md)（`CMP-FEAT-DX9`）与[OpenGL 共享](gl-sharing/README.md)（`CMP-FEAT-GLSH`）再各占一种对端：D3D9 与 D3D10 只能给旧式全局共享句柄、同步只用事件查询，OpenGL 经 mesa WGL 的互操作接口给 NT 句柄、取得时用 `GLsync`。五者共同的前提是实现已能列平台与设备、编译并运行内核，那件事由 OpenCL 测试与一致性的 [clprobe](../opencl-testing/clprobe/README.md)（`CMP-CTS-PROBE`）判定。

## 各小模块怎样配合

五者按同一个方向排列：先让实现报出与硬件相符的项，再把跨进程传进来的资源接到这些项上。

1. [扩展](extensions/README.md)（`CMP-FEAT-EXT`）改 gallium panfrost 的屏能力与 rusticl 的报项开关，报出设备标识、线性图像与子组。判定的纯函数在 `src/gallium/drivers/panfrost/pan_device_id.h`、`pan_subgroup_caps.h` 与 `pan_compute_caps.h`。
2. [外部内存与同步](external/README.md)（`CMP-FEAT-EXTM`）给同一块屏加两组回调：按 NT 句柄导入外部内存，以及信号量的建、导入与导出。导入的判定在 `src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h`，栅栏的建、开、导出在 `src/gallium/drivers/panfrost/pan_fence.c` 与 `src/panfrost/lib/kmod/pan_wddm_fence.c`。
3. [D3D11 互操作](d3d11-sharing/README.md)（`CMP-FEAT-D3D11`）不新增导入路径：它从 D3D11 资源取 NT 句柄，交给第 2 项那条导入路径，再用第 2 项能导入的栅栏给 acquire 与 release 排顺序。rusticl 一侧的实现在 `src/gallium/frontends/rusticl/rusticl_d3d11.h`、`rusticl_d3d11.c` 与 `src/gallium/frontends/rusticl/core/d3d11.rs`。
4. [D3D9 媒体表面与 D3D10 共享](dx9-d3d10/README.md)（`CMP-FEAT-DX9`）给 gallium panfrost 加一条按旧式全局共享句柄打开资源的路（`WINSYS_HANDLE_TYPE_SHARED`），D3D10 与 D3D9Ex 都走它；NV12 按亮度、色度两个平面导入。没有共享句柄的资源走拷贝式路径：D3D10 建一份 STAGING 资源、D3D9 建一份 SYSTEMMEM 的暂存表面，acquire 时读进 CL 对象、release 时写回。取得与释放只用事件查询，因为两种 API 都没有可共享的栅栏。rusticl 一侧在 `rusticl_d3d10.c`、`rusticl_dx9.c` 与 `core/d3d10.rs`、`core/dx9.rs`。
5. [OpenGL 共享](gl-sharing/README.md)（`CMP-FEAT-GLSH`）按 `CL_GL_CONTEXT_KHR` 与 `CL_WGL_HDC_KHR` 对上 GL 设备，经 `wglMesaGLInteropExportObject` 取得 NT 句柄、行距与修饰符，再走第 2 项那条导入路径；取得时用 `wglMesaGLInteropFlushObjects` 给出的 `GLsync` 等在应用线程上。rusticl 一侧在 `rusticl_wgl.c`、`core/gl.rs` 与 `core/memory.rs`。

五处判断"收不收"的代码都写成只依赖标准头的纯函数（`pan_resource_ext_mem_win32.h`、`rusticl_d3d11.h`、`rusticl_d3d10.h`、`rusticl_dx9.h`、`rusticl_wgl.h`），主机单测直接包含它们，不建屏、不访问 WDDM、COM 与 GL。

## 开关

按对端分成四项，Windows 上四项都缺省报出，环境变量作恢复手段：

| 报的项 | 开关 | 缺省 |
|---|---|---|
| `cl_khr_device_uuid`、`cl_khr_image2d_from_buffer`、子组类三项 | 无，屏给了回调或取值就报 | 报 |
| `cl_khr_external_memory`、`cl_khr_external_memory_win32`、`cl_khr_semaphore`、`cl_khr_external_semaphore`、`cl_khr_external_semaphore_dx_fence` | 无，屏给了回调就报 | 报 |
| `cl_khr_d3d11_sharing` | 环境变量 `RUSTICL_FEATURES` 含 `d3d11=0` 时关 | Windows 上报 |
| `cl_khr_d3d10_sharing` | 环境变量 `RUSTICL_FEATURES` 含 `d3d10=0` 时关 | Windows 上报 |
| `cl_khr_dx9_media_sharing` | 环境变量 `RUSTICL_FEATURES` 含 `d3d9=0` 时关（项名沿用 `dx9`） | Windows 上报 |
| `cl_khr_gl_sharing` | 环境变量 `RUSTICL_FEATURES` 含 `gl=0` 时关 | Windows 上报 |

四项都缺省报出的理由：四项各有上板结论，零拷贝打不开的资源都由各自的拷贝式路径接住（D3D11 是 CPU 暂存与 GPU 影子，D3D10 与 D3D9 是 CPU 暂存），程序看到的不再是一个"报出来但建对象全失败"的扩展。恢复手段是环境变量：写 `<项名>=0` 关掉对应的那一项，写 `=1` 与不设相同。

```
RUSTICL_FEATURES=d3d11=0,d3d10=0,d3d9=0,gl=0
```

`cl_khr_gl_sharing` 缺省报出时仍要设备侧的条件成立：设备报 UUID、屏能按句柄导入、进程里有 `opengl32.dll` 的 WGL 入口，三者缺一就不给这台设备报这一项，见 [OpenGL 共享](gl-sharing/README.md)。

所有开关只在 Windows 上认，读到时各写一行日志。`RUSTICL_FEATURES` 的取值、生效时机与日志行见各小模块的 README：D3D11 见 [D3D11 互操作的开关](d3d11-sharing/README.md#开关)，D3D10 与 D3D9 见 [D3D9 媒体表面与 D3D10 共享](dx9-d3d10/README.md)，OpenGL 见 [OpenGL 共享的开关](gl-sharing/README.md#开关)。

## 与 Vulkan 驱动互操作的现状

本项目的 Vulkan 驱动导出内存的 `OPAQUE_WIN32` 与 `OPAQUE_WIN32_KMT` 句柄，时间线信号量按 `OPAQUE_WIN32` 与 `D3D12_FENCE` 导入导出，见 [Win32 外部内存与同步](../../vulkan/device-memory/win32-external/README.md)。OpenCL 导入本项目的 Vulkan 驱动的导出：外部内存这一侧只收 NT 句柄（`CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR`），头部无效、描述块带 `VK_EXPORT` 时按描述块还原缓冲与二维图像（线性、16x16 交错、AFBC 0x51 三种布局，可以有多级 mip 与多层），见[外部内存与同步的设计](external/design.md#头部无效、描述块带%20VK_EXPORT%20的分配)；信号量这一侧只收 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`。端到端由 `clinterop` 的 Vulkan 对端两项判，切片名 `clinterop-vulkan-mem` 与 `clinterop-vulkan-uuid`，见[外部内存与同步的测试](external/testing.md#开发板判据)。

- 两边的驱动 UUID 相等：两侧同一串、同一取法，串只有两段——meson 的 `PACKAGE_VERSION` 与 `MESA_GIT_SHA1`，取摘要（本版 mesa 是 BLAKE3）的前 16 字节，不含编译时刻；实现只有一份，在 `src/panfrost/lib/pan_driver_uuid.h`，OpenCL 一侧（`CL_DRIVER_UUID_KHR`）与本项目 Vulkan 驱动（`driverUUID`）都调它。设备 UUID 与 LUID 两边也相同，应用可据此判断两个设备在同一块 GPU 上、同一份驱动。
- 开发板上的验证改用 D3D11 的共享资源与 D3D11 一侧建的共享栅栏（底层是 D3DKMT 监视栅栏），判据见 [外部内存与同步的测试](external/testing.md) 与 [D3D11 互操作的测试](d3d11-sharing/testing.md)。
- Vulkan 一侧的导出不在本模块的范围。这条现状的完整写法见 [外部内存与信号量的外部规则](external/platform.md#与%20Vulkan%20驱动互操作的现状)。

## 共用什么

| 共用 | 内容 | 写在哪 |
|---|---|---|
| 能力上限的取值 | 每组 1024 线程、共享内存 32768 字节，与 Vulkan 驱动报告的上限对齐 | [panfrost 计算能力](../rusticl-win/panfrost-caps/README.md)（`CMP-RCL-PCAPS`） |
| 硬件缺的能力 | Mali-G610 没有矩阵单元；FP64 也没有，因此不报 | [计算接口 › 算力与带宽](../README.md#算力与带宽) |
| 跨接口传资源的通道 | Windows 上 Vulkan 只按 NT 句柄导入 D3D11 共享纹理，fd 方式一律拒绝 | [显存与地址映射](../../vulkan/device-memory/memory/README.md)（`VK-DEV-MEM`） |
| 共享资源的句柄 | 旧式与 NT 两种共享句柄，打开方校验资源描述 | [跨进程共享资源](../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`） |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 每组线程数与共享内存的取值 | [panfrost 计算能力](../rusticl-win/panfrost-caps/README.md)（`CMP-RCL-PCAPS`） |
| POSIX 设施、DLL 与导出表 | [rusticl Windows 移植](../rusticl-win/README.md)（`CMP-RCL`） |
| 注册值写进哪个 INF、各架构怎样加载 | [OpenCL 注册与多架构](../opencl-reg/README.md)（`CMP-REG`） |
| 共享资源在 D3D 侧与 Vulkan 侧的创建与校验 | [跨进程共享资源](../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）与[显存与地址映射](../../vulkan/device-memory/memory/README.md)（`VK-DEV-MEM`） |
| 这些能力是否真的可用 | [OpenCL 测试与一致性](../opencl-testing/README.md)（`CMP-CTS`） |

## 下级模块

<!-- docs-tree:begin -->
- [扩展](extensions/README.md)（`CMP-FEAT-EXT`）：子组、整数原子与图像能力。
- [D3D11 互操作](d3d11-sharing/README.md)（`CMP-FEAT-D3D11`）：cl_khr_d3d11_sharing：经 NT 共享句柄与 D3D 用户态驱动共享资源。
- [外部内存与同步](external/README.md)（`CMP-FEAT-EXTM`）：OpenCL 一侧与 Vulkan 互操作的外部内存与信号量；Vulkan 一侧的 Win32 句柄归 Vulkan 的 Win32 外部内存与同步一行。
- [OpenGL 共享](gl-sharing/README.md)（`CMP-FEAT-GLSH`）：cl_khr_gl_sharing，经 mesa WGL 的 GL 互操作接口。
- [D3D9 媒体表面与 D3D10 共享](dx9-d3d10/README.md)（`CMP-FEAT-DX9`）：cl_khr_dx9_media_sharing（DXVA2 表面、NV12）与 cl_khr_d3d10_sharing。
<!-- docs-tree:end -->
