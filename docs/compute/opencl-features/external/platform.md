# 外部内存与信号量的外部规则

- 文档号：`CMP-FEAT-EXTM`。

OpenCL 的外部内存与外部信号量按句柄在实现之间传对象。本节写规范与系统对句柄类型、导入形状与栅栏语义的要求。本项目的做法见 [design.md](design.md)。

依据里的代码路径相对 mesa 源码树 `src/`；`driver/` 与 `docs/` 相对主仓库。

## 句柄类型

| 规范名字 | 常量 | 本项目 | 依据 |
|---|---|---|---|
| `cl_khr_external_memory` | 扩展名 | 报 | `[SDK: include/CL/cl_ext.h:1881]` |
| `cl_khr_external_memory_win32` | 扩展名 | 报 | `[SDK: include/CL/cl_ext.h:1981]` |
| `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` | `0x2061` | 报（NT 句柄） | `[SDK: include/CL/cl_ext.h:1989]` |
| `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KMT_KHR` | `0x2062` | 不报（旧式全局句柄） | `[SDK: include/CL/cl_ext.h:1990]` |
| `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_NAME_KHR` | `0x2069` | 不报（按名字打开，没有测试路径） | `[SDK: include/CL/cl_ext.h:1991]` |
| `cl_khr_external_semaphore`、`..._dx_fence` | 扩展名 | 报 | `[SDK: include/CL/cl_ext.h:1996、2052-2060]` |
| `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR` | `0x2056` | 不报（不透明句柄，不能表达栅栏的取值） | `[SDK: include/CL/cl_ext.h:2125]` |
| `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KMT_KHR` | `0x2057` | 不报 | `[SDK: include/CL/cl_ext.h:2126]` |
| `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` | `0x2059` | 报（NT 句柄，D3D11 与 D3D12 栅栏的共享句柄都归这一种） | `[SDK: include/CL/cl_ext.h:2060]` |

查询项：`CL_PLATFORM_EXTERNAL_MEMORY_IMPORT_HANDLE_TYPES_KHR` 为 `0x2044`，`CL_DEVICE_EXTERNAL_MEMORY_IMPORT_HANDLE_TYPES_KHR` 为 `0x204F`，`CL_DEVICE_EXTERNAL_MEMORY_IMPORT_ASSUME_LINEAR_IMAGES_HANDLE_TYPES_KHR` 为 `0x2052` `[SDK: include/CL/cl_ext.h:1891-1895]`。

## 导入的形状

| 规则 | 内容 | 依据 |
|---|---|---|
| 句柄指整个分配 | 导入的对象从分配的起点开始，对象偏移为 0；句柄里的分配不能只取一段 | `[推断]` |
| 大小按分配算 | 分配大小是建侧按 4 KiB 取整后的值，比请求字节数大一页以内的余量 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| 图像只在线性时可导入 | 报 `ASSUME_LINEAR` 的句柄类型，应用就不必为图像带行距 | `[SDK: include/CL/cl_ext.h:1895]` |
| 行距来自建侧 | 行距由建侧私有数据给，打开侧不按宽度重算；建侧按 256 B 对齐 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| 行距要装得下一行像素 | kmod 只核行距非零且是 256 B 的整数倍，不核大小；"不小于一行像素"由导入判定的纯函数核，对齐阈值 64 B | 见 `src/panfrost/vulkan/panvk_ext_mem_win32.h` |
| 句柄的原主仍是建侧 | 导入方只关本进程打开的句柄，不销毁对方的分配 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |

## 栅栏与二值信号量

| 规则 | 内容 | 依据 |
|---|---|---|
| 监视栅栏是 64 位单调计数器 | 初值由建方给，只能前进 | `[SDK: shared/d3dukmdt.h:1866-1871]` |
| 等一个点等于等"计数器不小于该值" | GPU 等与 CPU 等都按点比大小，计数器达到或超过该点即满足 | 见 `src/panfrost/lib/kmod/pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_cpu`（快路径按"当前值不小于点"判满足） |
| 共享要建时置位 | 建对象时 `Shared` 与 `NtSecuritySharing` 都置 1，才能用 `D3DKMTShareObjects` 出 NT 句柄；只置 `NtSecuritySharing` 时建栅栏回 0xC000000D，见 [dxgkrnl 的监视栅栏规则](../../../umd-common/kmod-win/sync/platform.md) | `[SDK: shared/d3dukmdt.h:1762-1763]` `[SDK: shared/d3dkmthk.h:4655、5890-5896]` |
| 打开共享栅栏要二版结构 | 只有二版出 CPU 映射，没有它读不到计数器当前值 | `[SDK: shared/d3dkmthk.h:1687-1692、1695-1715]` |
| TDR 推饱和值 | 设备复位时栅栏被推到 `UINT64_MAX`，两侧都按设备丢失处理 | `[SDK: shared/d3dukmdt.h:1786-1788]`，见 [dxgkrnl › 调度](../../../external/dxgkrnl/scheduling.md) |
| 二值语义只有"已发信号"与"未发信号" | 信号置为已发信号；等待等与它配对的那次信号到达，完成时复位为未发信号，信号与等待一一配对。监视栅栏没有复位。按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 导入的信号量由应用给取值，本进程建的信号量由实现按自己的计数取点，见 [design.md › 二值信号量怎么落到计数值上](design.md#二值信号量怎么落到计数值上) | `[推断]`；Vulkan 规范的同一条见 `[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:4559-4564]` |
| D3D12 栅栏类型的信号量要由应用给取值 | 等待在栅栏值不小于给的值时完成，信号把栅栏推到给的值 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13910-13913]` |
| 不要取值的项忽略应用的取值 | 列表里混有要取值与不要取值的项时，`sema_payload_list` 要给全长，不要取值的项照规范忽略应用给的取值 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13915-13920]` |
| 没有项要取值时取值表可以给 `NULL` | `sema_payload_list` 给 `NULL` 时不返回错误，给了一张表时表里的取值照规范忽略 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:14019-14021、14116-14119]` |
| 有项要取值而取值表为 `NULL` 时拒绝 | `clEnqueueWaitSemaphoresKHR` 与 `clEnqueueSignalSemaphoresKHR` 可返回 `CL_INVALID_VALUE` | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13922-13925、14087-14089]` |
| GPU 等待扣住同一上下文的后续提交 | 等待排在上下文上，未满足前该上下文后面的提交都不执行，因此等一个未排入 GPU 的点会把后续作业一起扣住 | 见 `src/panfrost/lib/kmod/pan_wddm_fence.h` 的 `pan_wddm_fence_wait_from_gpu` |

D3D11 一侧建栅栏与排点：`ID3D11Device5::CreateFence` 与 `OpenSharedFence` `[SDK: um/d3d11_4.h:1029、1037]`，`ID3D11Fence::CreateSharedHandle` `[SDK: um/d3d11_3.h:4316]`，`ID3D11DeviceContext4::Signal` 与 `Wait` `[SDK: um/d3d11_3.h:5813-5826]`。

## 设备标识

| 规则 | 内容 | 依据 |
|---|---|---|
| `cl_khr_device_uuid` 要两个 UUID | 设备 UUID 与驱动 UUID 都不为空时才报这个扩展 | 见 `src/gallium/frontends/rusticl/core/device.rs` |
| 设备 UUID 与 Vulkan 驱动同法 | 由厂商号、设备号与 8 字节 0 拼成 16 字节 | 见 `src/panfrost/vulkan/panvk_vX_physical_device.c` |
| 驱动 UUID 认的是"哪个驱动版本" | 同一个驱动版本的两个实现应报同一个值；两个不同版本的驱动应报不同值 | `[推断]` |
| 跨接口判同一个驱动 | 外部内存的双方是否可以直接传句柄，规范按设备 UUID 与驱动 UUID 是否都相等来判断 | `[推断]` |

## 与 Vulkan 驱动互操作的现状

本项目的 Vulkan 驱动导出内存的 `OPAQUE_WIN32` 与 `OPAQUE_WIN32_KMT` 句柄，时间线信号量按 `OPAQUE_WIN32` 与 `D3D12_FENCE` 导入导出，见 [Win32 外部内存与同步](../../../vulkan/device-memory/win32-external/README.md)。OpenCL 导入本项目的 Vulkan 驱动的导出：头部无效、描述块带 `VK_EXPORT` 时按描述块还原缓冲与二维图像（线性、16x16 交错、AFBC 0x51 三种布局，可以有多级 mip 与多层），见 [设计](design.md#头部无效、描述块带%20VK_EXPORT%20的分配)。驱动 UUID 两侧同值（串只有 `PACKAGE_VERSION` 与 `MESA_GIT_SHA1`，取摘要的前 16 字节），设备 UUID 与 LUID 也同值。端到端由 `clinterop` 的 Vulkan 对端两项判，切片名 `clinterop-vulkan-mem` 与 `clinterop-vulkan-uuid`（见[测试](testing.md#开发板判据)）；D3D11 一侧的共享资源与共享栅栏（底层是 D3DKMT 监视栅栏）仍是缺省的对端。
