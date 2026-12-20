# D3D11 共享资源的外部规则

- 文档号：`CMP-FEAT-D3D11`。

OpenCL 要拿一份 D3D11 资源做内存对象，必须先把这份资源在另一个设备上打开。本节写系统与规范对这一过程的要求。本项目的做法见 [design.md](design.md)。

依据里的代码路径相对 mesa 源码树 `src/`；`driver/`、`docs/` 与 `OpenCL` 头文件相对主仓库。CTS 源码指 OpenCL-CTS 的提交 `43111c0c7c7f`，`test_conformance/…` 相对它的根。

## 设备与句柄

| 规则 | 内容 | 依据 |
|---|---|---|
| 分配句柄按设备算 | `D3DKMT_OPENRESOURCE` 的入参是 `hDevice`，出参 `hResource` 只在这个设备内有效 | `[SDK: shared/d3dkmthk.h:1642-1662]` |
| 跨设备只能走共享句柄 | 建分配时置 `CreateShared` 出 32 位全局句柄，置 `NtSecuritySharing` 出 NT 句柄；两者互斥 | `[SDK: shared/d3dkmthk.h:1552-1561、1608-1640]` |
| NT 句柄不带全局句柄 | `CreateShared` 且不带 `NtSecuritySharing` 时才回填 `hGlobalShare` | `[SDK: shared/d3dkmthk.h:1612]` |
| D3D11 侧取 NT 句柄 | `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`（0x800）与 `D3D11_RESOURCE_MISC_SHARED`（0x2）一起给，再经 `IDXGIResource1::CreateSharedHandle` 取句柄 | `[SDK: um/d3d11.h:1251、1259]`，Vulkan 驱动一侧见 `src/vulkan/wsi/wsi_common_win32.cpp` |
| 旧式共享资源 | 只带 `D3D11_RESOURCE_MISC_SHARED`，经 `IDXGIResource::GetSharedHandle` 得全局句柄，打开走 `D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource` | `[SDK: shared/d3dkmthk.h:1765-1770、1642-1662]` |
| 打开前先查询长度 | `D3DKMTQueryResourceInfoFromNtHandle` 在 `pPrivateRuntimeData` 为空时用 `PrivateRuntimeDataSize` 回"要多大的运行时私有数据" | `[SDK: shared/d3dkmthk.h:1752-1761]` |
| 句柄按进程各算各的 | 打开得到的资源句柄，以及另回的键控互斥与同步对象句柄，关资源不代关 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |

## 本项目共享资源的形状

D3D11 一侧由本项目的 D3D 用户态驱动建分配，OpenCL 一侧只是打开方。打开方能接受的范围由建侧的私有数据决定：

| 规则 | 内容 | 依据 |
|---|---|---|
| 两级私有数据 | 资源级 `RKG_SURF_PRIV` 56 B（表面描述），分配级 `RKG_ALLOC_PRIV2` 48 B（请求尺寸） | 见 `driver/rk3588gpu_wddm.h` 的 `RKG_SURF_PRIV` 与 `RKG_ALLOC_PRIV2` |
| 表面描述逐字段核对 | 魔数、版本、宽高非零、`Pitch` 是 256 B 的整数倍、单 mip 单 array 单采样、`Modifier` 为 0（线性）、`Pitch × Height ≤ Size` | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| 单一分配 | `NumAllocations` 必须为 1 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| 只有部分资源走共享路径 | 单 mip、单 array、无多重采样的 2D 纹理才自建共享分配；其余（含缓冲与 3D 纹理）退回设备分配，取不到共享句柄 | 见 `src/gallium/frontends/d3d10umd/Resource.cpp` 与[跨进程共享资源](../../../d3d-umd/resources/shared-resources/README.md) |
| 行距由建侧给 | 行距按宽度与每像素字节数计算后再对齐 256 B，打开方不按宽度重算 | 见 `src/gallium/frontends/d3d10umd/Resource.cpp` 与 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |

## 同步

| 规则 | 内容 | 依据 |
|---|---|---|
| 监视栅栏是 64 位计数器 | 建时给初值，系统回 CPU 只读映射与 GPU 读写映射 | `[SDK: shared/d3dukmdt.h:1866-1871]` |
| 共享与不共享由标志定 | `Shared`、`NtSecuritySharing`、`NoGPUAccess`（不进 GPU 地址空间）、`NoSignalMaxValueOnTdr` | `[SDK: shared/d3dukmdt.h:1756-1793]` |
| 导出 NT 句柄 | `D3DKMTShareObjects(cObjects, hObjects, pObjectAttributes, dwDesiredAccess, &hNtHandle)`；建对象时置 `NtSecuritySharing` 才采用这条路 | `[SDK: shared/d3dkmthk.h:5890-5896、4655]` |
| 打开共享栅栏 | 一版 `D3DKMTOpenSyncObjectFromNtHandle` 只出 `hSyncObject`，不给 CPU 映射；二版带 `hDevice` 与 `Flags`，出 CPU 映射与 GPU 映射 | `[SDK: shared/d3dkmthk.h:1687-1692、1695-1715]` |
| TDR 会推饱和值 | 设备复位时系统把被复位上下文的栅栏推到 `UINT64_MAX`，`NoSignalMaxValueOnTdr` 置位才免除 | `[SDK: shared/d3dukmdt.h:1786-1788]`，见 [dxgkrnl › 调度](../../../external/dxgkrnl/scheduling.md) |
| D3D11 一侧排栅栏 | `ID3D11Device5::CreateFence` 与 `OpenSharedFence`；`ID3D11Fence::CreateSharedHandle`；`ID3D11DeviceContext4::Signal` 与 `Wait` 把栅栏排进 D3D11 队列 | `[SDK: um/d3d11_4.h:1029、1037]` `[SDK: um/d3d11_3.h:4316、5813-5826]` |
| 事件查询是最低要求 | `ID3D11DeviceContext::Flush` 加一个 `D3D11_QUERY_EVENT` 查询；查询完成时此前的命令已做完 | `[SDK: um/d3d11.h:8557、6445]` `[推断]` |

## OpenCL 规范对 D3D11 互操作的要求

- 入口是四个建档函数 `clGetDeviceIDsFromD3D11KHR`、`clCreateFromD3D11BufferKHR`、`clCreateFromD3D11Texture2DKHR`、`clCreateFromD3D11Texture3DKHR` `[SDK: include/CL/cl_d3d11.h:103-146]`，以及两个入队函数 `clEnqueueAcquireD3D11ObjectsKHR`、`clEnqueueReleaseD3D11ObjectsKHR` `[SDK: include/CL/cl_d3d11.h:148-223]`。
- 错误码 `CL_INVALID_D3D11_RESOURCE_KHR` 为 `-1007`，`CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR` 为 `-1008`，`CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` 为 `-1009` `[SDK: include/CL/cl_d3d11.h:75-78]`。
- 只有上下文建自同一个 D3D11 设备，才能用这个设备建的资源。上下文持有该 D3D11 设备的引用计数 `[网页: https://raw.githubusercontent.com/KhronosGroup/OpenCL-Registry/main/sdk/2.1/docs/man/xhtml/cl_khr_d3d11_sharing.html]`。
- 建对象时增加资源的内部引用计数，OpenCL 对象的引用计数归零时减回来 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5020-5024]`；D3D11 资源删除后继续用对应的 OpenCL 对象，行为未定义，本实现因此持有一份 COM 引用，`CL_MEM_D3D11_RESOURCE_KHR` 返回的指针在对象生命期内有效 `[参考: ext-src\opencl-docs\api\opencl_architecture.asciidoc:994-999]`。

## CTS 的 d3d11 组建资源的形状

| 位置 | 内容 | 依据 |
|---|---|---|
| 缓冲 | 一律 `MiscFlags = 0`，没有共享标志 | 见 CTS 源码的 `test_conformance/d3d11/buffer.cpp` |
| 二维纹理 | 一律 `MiscFlags = 0`。尺寸表里 65×17 那一组的 `MiscFlags` 一栏写着 `D3D11_RESOURCE_MISC_SHARED`，但建资源时不读这一栏，写死为 0 | 见 CTS 源码 `test_conformance/d3d11/texture2d.cpp` 的尺寸表 `texture2DSizes` 与建资源的 `SubTestTexture2D` |
| 多 mip 与多 array | 9 组用例里 4 组多 mip（2 到 4 层），另有一组 `MipLevels = 0`（取完整链，256×256 为 9 层）；两组多 array（6 层与 256 层）；子资源号按 `D3D11CalcSubresource(mip, slice, MipLevels)` 算 | 见 CTS 源码 `test_conformance/d3d11/texture2d.cpp` 的 `texture2DSizes` 与 `SubTestTexture2D` |
| 三维纹理 | `MiscFlags` 全为 0 | 见 CTS 源码的 `test_conformance/d3d11/texture3d.cpp` |

结论：CTS 的 d3d11 组全部按非共享资源建对象。规范不许以没有共享标志为由拒绝，本实现对这些资源走拷贝式影子：二维纹理缺省走 GPU 影子（不支持 NT 共享或线性导入的格式自动退回 CPU 暂存，设 `RUSTICL_D3D11_GPU_SHADOW=0` 时强制走 CPU 暂存），缓冲与三维纹理走 CPU 暂存，见 [design.md](design.md#拷贝式影子)。改动前（只收共享资源）这一组 268 项只过 7 项，其余 261 项都在建对象时被拒。
