---
id: CMP-FEAT-DX9
title: D3D9 媒体表面与 D3D10 共享
paths:
  - mesa:src/gallium/frontends/rusticl/rusticl_d3d10.h
  - mesa:src/gallium/frontends/rusticl/rusticl_d3d10.c
  - mesa:src/gallium/frontends/rusticl/core/d3d10.rs
  - mesa:src/gallium/frontends/rusticl/api/platform.rs
  - mesa:src/gallium/frontends/rusticl/api/context.rs
  - mesa:src/gallium/frontends/rusticl/api/memory.rs
  - mesa:src/gallium/frontends/rusticl/core/d3d_share.rs
  - mesa:src/gallium/frontends/rusticl/rusticl_dx9.h
  - mesa:src/gallium/frontends/rusticl/rusticl_dx9.c
  - mesa:src/gallium/frontends/rusticl/core/dx9.rs
  - mesa:src/gallium/frontends/rusticl/rusticl_dx9_test.c
---
# D3D9 媒体表面与 D3D10 共享

cl_khr_dx9_media_sharing（DXVA2 表面、NV12）与 cl_khr_d3d10_sharing。

## 职责

- 负责：`cl_khr_d3d10_sharing` 与 `cl_khr_dx9_media_sharing`。经全局共享句柄与 D3D10、D3D9Ex 共享资源与媒体表面。
- 不负责：D3D 侧的句柄创建、打开校验与跨进程同步，归 [跨进程共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）。
- 不负责：注册值写进哪个 INF，归 [ICD 注册](../../opencl-reg/icd/README.md)（`CMP-REG-ICD`）。
- 依赖：`CMP-RCL`。rusticl 要先能建上下文与内存对象，共享的资源才有落脚处。
- 依赖：`D3D-RES-SHR`。全局共享句柄由 D3D 侧创建与校验，OpenCL 这一侧只按句柄打开。

本文写 D3D9 媒体表面与 D3D10 的开关、设备匹配、上下文、内存对象与取得释放。外部规则与出处见 [platform.md](platform.md)，测试程序与每项的判据见 [testing.md](testing.md)。

## D3D10 的开关

`cl_khr_d3d10_sharing` 在 Windows 上缺省报出。关掉的做法是在环境变量 `RUSTICL_FEATURES` 里写 `d3d10=0`：

```
RUSTICL_FEATURES=d3d10=0
```

- 只在 Windows 上认这个开关。别的平台设了也不报扩展，只写一行说明。
- 生效时机：`RUSTICL_FEATURES` 在每个进程里只读一次，在 `clGetPlatformIDs` 建平台时读；`clGetExtensionFunctionAddress` 早于建平台被调用时，在那一刻读，见 `src/gallium/frontends/rusticl/core/platform.rs`。进程启动之后改环境变量不影响本进程，要重启进程才生效。
- 读到时向 stderr 写一行（写了 `=0` 时换成 `the sharing extension is turned off`）：

  ```
  rusticl: RUSTICL_FEATURES=d3d10=1: the sharing extension is reported by default, resources without a shared handle are copied at acquire and release through a staging allocation
  ```

- 报的扩展名与版本：`cl_khr_d3d10_sharing` 1.0.0。
- 开关打开之后，`clGetExtensionFunctionAddress` 才给出这组扩展的入口。没开时按未知名字回空指针。

为什么缺省报出：不带共享标志的资源由拷贝式路径接住（一份 STAGING 资源，acquire 时读进、release 时写回），程序看到的不再是一个"报出来但建对象全失败"的扩展。遇到问题的程序写 `d3d10=0` 关掉即可；写 `=1` 与不写相同。

## D3D10 的设备匹配

`clGetDeviceIDsFromD3D10KHR` 把 D3D10 的设备对上本平台的 OpenCL 设备，只按适配器 LUID 比：

| 步 | 做什么 |
|---|---|
| 1 | 应用给出设备源与对象：`CL_D3D10_DEVICE_KHR` 配 `ID3D10Device`，`CL_D3D10_DXGI_ADAPTER_KHR` 配 `IDXGIAdapter` |
| 2 | 驱动从对象取适配器 LUID：设备先 `QueryInterface` 到 `IDXGIDevice` 再 `GetAdapter`，适配器直接 `GetDesc` |
| 3 | 适配器 LUID 的 8 字节与每台 OpenCL 设备的 `CL_DEVICE_LUID_KHR` 逐字节比 |
| 4 | 相同的那台就是结果；没有相同的回 `CL_DEVICE_NOT_FOUND` |

- 两边的 8 字节是同一个适配器 LUID 的两种取法。OpenCL 设备报的 LUID 取自打开适配器时用的那个值，开发板实测为 `00000000:0000ac59`，见[设备标识](../extensions/README.md#luid-与-cl_device_luid_valid_khr)。
- LUID 的字节序：低 32 位在前，高 32 位在后，按小端写，与 D3D11 一侧相同。写反了两边就永远对不上。
- 一个适配器只有一台 OpenCL 设备，`CL_PREFERRED_DEVICES_FOR_D3D10_KHR` 与 `CL_ALL_DEVICES_FOR_D3D10_KHR` 回同一台设备。设备集只用来校验取值，不改变结果。
- 全 0 的 LUID 表示没有适配器，按 `CL_INVALID_D3D10_DEVICE_KHR` 拒绝。
- 报扩展不按设备挑：在 Windows 上开了开关就报，入口也照给。设备没有 LUID 时（例如电脑上的 llvmpipe 档）`clGetDeviceIDsFromD3D10KHR` 按 LUID 找不到设备，回 `CL_DEVICE_NOT_FOUND`。

## D3D10 的上下文

建上下文时用属性 `CL_CONTEXT_D3D10_DEVICE_KHR` 把 D3D10 设备交给本实现，值是 `ID3D10Device` 指针：

- 本实现取一次 COM 引用，上下文销毁时放掉。应用在建完上下文之后自己 `Release` 这台设备不影响本实现。
- 开关没开时这个属性名不被接受，`clCreateContext` 回 `CL_INVALID_PROPERTY` 并写一行原因。
- 属性值为 NULL（属性的缺省值）时等于没指定 D3D10 设备，上下文仍然正常建立。
- D3D10 设备要与上下文的每台 OpenCL 设备在同一个适配器上（按适配器 LUID 比，与设备匹配同一判据），否则回 `CL_INVALID_D3D10_DEVICE_KHR` 并写一行原因。不报 LUID 的设备（电脑上的 llvmpipe 档）因此无法创建带 D3D10 设备的上下文。
- 同时指定 D3D11 互操作（`CL_CONTEXT_D3D11_DEVICE_KHR` 非空）或 OpenGL 互操作（`CL_GL_CONTEXT_KHR` 非空）时回 `CL_INVALID_OPERATION`。

`clGetContextInfo` 只认 `CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR`，恒为 `CL_TRUE`（实现优先用共享资源，非共享的走拷贝式路径）；开关没开时与不认识的查询项一样回 `CL_INVALID_VALUE`。`CL_CONTEXT_D3D10_DEVICE_KHR` 只是建上下文的属性名，不是查询项，回 `CL_INVALID_VALUE`；应用经 `CL_CONTEXT_PROPERTIES` 读回建上下文时给的设备。两种拒绝都写一行原因。条款见[参考 › 上下文属性](reference.md#上下文属性)。

## D3D10 的内存对象

`clCreateFromD3D10Texture2DKHR` 由二维纹理建图像对象：带共享标志、单 mip、单层的按 32 位全局共享句柄打开（零拷贝），其余形状走拷贝式路径。`clCreateFromD3D10BufferKHR` 与 `clCreateFromD3D10Texture3DKHR` 一律走拷贝式路径（建侧不共享缓冲与三维纹理）。

- 二维纹理带 `D3D10_RESOURCE_MISC_SHARED`（0x2）或 `_SHARED_KEYEDMUTEX`（0x10）、单 mip、单层时零拷贝；没有共享标志、多 mip、多层、缓冲与三维纹理都拷进一份 STAGING 资源，acquire 时读进、release 时写回，见 [design.md](design.md#资源走哪条路（拷贝式路径）)。
- 句柄是 D3D10 交出的 32 位全局共享句柄，不是 NT 句柄，本实现不关它；导入按 `WINSYS_HANDLE_TYPE_SHARED` 走，与 D3D9Ex 的共享表面同一条打开路径。拷贝式路径不导入，资源只要由上下文那台设备建就行。
- 无多重采样、非立方体、用途不是 `D3D10_USAGE_IMMUTABLE`、格式在下表之内才收；一维纹理没有建对象入口。资源要由上下文那台 D3D10 设备建。
- `clGetMemObjectInfo` 的 `CL_MEM_D3D10_RESOURCE_KHR` 回建对象的 `ID3D10Resource`，`clGetImageInfo` 的 `CL_IMAGE_D3D10_SUBRESOURCE_KHR` 回子资源号。

判定次序、同步与已知限制见 [design.md](design.md)，格式表、错误码与日志行见 [reference.md](reference.md#由-d3d10-的资源建对象)。

## D3D10 的取得与释放

`clEnqueueAcquireD3D10ObjectsKHR` 与 `clEnqueueReleaseD3D10ObjectsKHR` 只做事件查询，没有共享栅栏：

- 上下文属性 `CL_CONTEXT_INTEROP_USER_SYNC` 为 `CL_TRUE` 时不做事，应用自己同步。
- 否则 acquire 在应用线程上让 D3D10 设备 `Flush`、`End` 一个 `D3D10_QUERY_EVENT` 并轮询到完成，release 等到 CL 队列排空。每次 acquire 等待 CPU 一次，每次 release 等到 CL 做完。
- 记账与错误码照 D3D11 的表，换成 D3D10 的四个码（`CL_INVALID_D3D10_RESOURCE_KHR`、`CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR`、`CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR` 与 `CL_INVALID_MEM_OBJECT`）。
- 成功入队后各写一行日志，`sync path` 只有 `user sync` 与 `event query` 两种。

## D3D9 的开关

`cl_khr_dx9_media_sharing` 在 Windows 上缺省报出。关掉的做法是在环境变量 `RUSTICL_FEATURES` 里写 `d3d9=0`（项名沿用 `dx9`）：

```
RUSTICL_FEATURES=d3d9=0
```

- 只在 Windows 上认这个开关。别的平台设了也不报扩展，只写一行说明。
- 生效时机与 `d3d10` 相同：每个进程读一次，见 [D3D10 的开关](#D3D10%20的开关)。
- 读到时向 stderr 写一行（写了 `=0` 时换成 `the sharing extension is turned off`）：

  ```
  rusticl: RUSTICL_FEATURES=d3d9=1: the sharing extension is reported by default, resources without a shared handle are copied at acquire and release through a staging allocation
  ```

- 报的扩展名与版本：`cl_khr_dx9_media_sharing` 1.0.0。
- 开关打开之后，`clGetExtensionFunctionAddress` 与 `clGetExtensionFunctionAddressForPlatform` 才给出 `clGetDeviceIDsFromDX9MediaAdapterKHR`。没开时按未知名字回空指针。
- 另外三个入口（`clCreateFromDX9MediaSurfaceKHR`、`clEnqueueAcquireDX9MediaSurfacesKHR`、`clEnqueueReleaseDX9MediaSurfacesKHR`）尚未装入分派表，经 ICD 加载器的调用回 `CL_INVALID_OPERATION`。

为什么缺省报出：与 D3D10 相同，没有共享句柄的表面由拷贝式路径接住（一份 SYSTEMMEM 的暂存表面），见 [D3D10 的开关](#D3D10%20的开关) 与 [design.md](design.md#资源走哪条路（D3D9）)。

## D3D9 的适配器类型与设备匹配

`clGetDeviceIDsFromDX9MediaAdapterKHR` 收 `num_media_adapters` 个适配器，每一项的类型可以不同：

| 适配器类型 | 收的对象 | 本实现 |
|---|---|---|
| `CL_ADAPTER_D3D9_KHR`（0x2020） | `IDirect3DDevice9` | 支持设备查询与上下文；表面一律没有共享句柄 |
| `CL_ADAPTER_D3D9EX_KHR`（0x2021） | `IDirect3DDevice9Ex` | 支持 |
| `CL_ADAPTER_DXVA_KHR`（0x2022） | `IDXVAHD_Device` | 不支持 |

DXVA 不支持的原因：`IDXVAHD_Device` 只继承 `IUnknown`，没有取得 D3D 设备或适配器的方法，判不出它在哪个适配器上，取不到可比的 LUID。规范允许实现不必支持全部适配器类型。因此 DXVA 项在设备查询里不对应任何设备：只有 DXVA 项时回 `CL_DEVICE_NOT_FOUND`；上下文属性 `CL_CONTEXT_ADAPTER_DXVA_KHR` 回 `CL_INVALID_DX9_MEDIA_ADAPTER_KHR`；建表面时 `adapter_type` 为 DXVA 回 `CL_INVALID_OPERATION`（该处随表面单装入）。

匹配按适配器 LUID 逐字节比，与 D3D11、D3D10 同一判据：

| 步 | 做什么 |
|---|---|
| 1 | 每项按类型取适配器 LUID；DXVA 项跳过 |
| 2 | 8 字节与每台 OpenCL 设备的 `CL_DEVICE_LUID_KHR` 逐字节比 |
| 3 | 第一个相同的项对应的设备就是结果；没有相同的回 `CL_DEVICE_NOT_FOUND` |

- LUID 的字节序：低 32 位在前，高 32 位在后，按小端写，与 D3D11 一侧相同。
- 一个适配器只有一台 OpenCL 设备，`CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR` 与 `CL_ALL_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR` 回同一台设备。设备集只用来校验取值，不改变结果。
- 任一项的类型不在三种之内、对象为空、或取不到 LUID，回 `CL_INVALID_VALUE`。
- 开发板实测：D3D9 只有一个适配器（0 号，即本 GPU），LUID 为 `00000000:000097d3`，与 CL 设备的 LUID 相同；DXGI 一侧另有同名的虚拟显示器适配器，LUID 为 `00000000:00014c6e`。设备匹配因此只按 LUID，不按名称或 ID。D3D10 一节记录的 `00000000:0000ac59` 是更早一次验证的取值；两处都按各自读到的值比，不写死。
- 报扩展不按设备挑：在 Windows 上开了开关就报，入口也照给。设备没有 LUID 时（例如电脑上的 llvmpipe 档）`clGetDeviceIDsFromDX9MediaAdapterKHR` 按 LUID 找不到设备，回 `CL_DEVICE_NOT_FOUND`。

适配器 LUID 的取法有两支，详见[参考 › D3D9 的适配器 LUID](reference.md#d3d9-的适配器-luid)：

1. 设备先 `GetCreationParameters` 取 `AdapterOrdinal`，再 `GetDirect3D` 拿创建它的 `IDirect3D9`，`QueryInterface(IID_IDirect3D9Ex)` 成功后调 `GetAdapterLUID`。
2. 取不到 `IDirect3D9Ex` 时，用同一 ordinal 的 `GetAdapterIdentifier` 的 `DeviceName` 调 gdi32 的 `D3DKMTOpenAdapterFromGdiDisplayName` 取 `AdapterLuid`，随后 `D3DKMTCloseAdapter`。

## D3D9 的上下文属性

建上下文时用三个属性之一把 D3D9 适配器交给本实现：

| 属性 | 取值 |
|---|---|
| `CL_CONTEXT_ADAPTER_D3D9_KHR`（0x2025） | `IDirect3DDevice9` 指针 |
| `CL_CONTEXT_ADAPTER_D3D9EX_KHR`（0x2026） | `IDirect3DDevice9Ex` 指针 |
| `CL_CONTEXT_ADAPTER_DXVA_KHR`（0x2027） | `IDXVAHD_Device` 指针 |

- 本实现取一次 COM 引用，上下文销毁时放掉。应用在建完上下文之后自己 `Release` 这台设备不影响本实现。
- 开关没开时这三个属性名不被接受，`clCreateContext` 回 `CL_INVALID_PROPERTY` 并写一行原因。
- 属性值为 NULL（属性的缺省值）时等于没指定适配器，上下文仍然正常建立。
- 三个属性互斥，同时指定两个时回 `CL_INVALID_OPERATION`。一个上下文只能建在一个媒体适配器上，一次指定两个无法满足。
- 与 D3D10、D3D11 或 OpenGL 的互操作同时指定时回 `CL_INVALID_OPERATION`。D3D10 与 D3D11 两节各自规定"与另一个图形 API 的互操作同时指定"回这个码，D3D9 是其中之一。
- `CL_CONTEXT_ADAPTER_D3D9_KHR` 与 `CL_CONTEXT_ADAPTER_D3D9EX_KHR` 的设备要与上下文的每台 OpenCL 设备在同一适配器上（按适配器 LUID 比，与设备匹配同一判据），否则回 `CL_INVALID_DX9_MEDIA_ADAPTER_KHR` 并写一行原因。不报 LUID 的设备（电脑上的 llvmpipe 档）因此无法创建带 D3D9 适配器的上下文。
- `CL_CONTEXT_ADAPTER_DXVA_KHR` 一律回 `CL_INVALID_DX9_MEDIA_ADAPTER_KHR`：本实现不支持 DXVA，判不出它在哪个适配器上。

三个属性都不是 `clGetContextInfo` 的查询项，查询时回 `CL_INVALID_VALUE` 并写一行原因；开关没开时与不认识的查询项一样回 `CL_INVALID_VALUE`。应用用 `CL_CONTEXT_PROPERTIES` 读回建上下文时给的适配器。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/rusticl/rusticl_d3d10.h` | 设备源、设备集、LUID 字节序、上下文属性互斥的判定；只依赖标准头，主机单测包含它 |
| `src/gallium/frontends/rusticl/rusticl_d3d10.c` | COM 调用：取适配器 LUID、加减 COM 引用；只在 Windows 编 |
| `src/gallium/frontends/rusticl/core/d3d10.rs` | 判定结果换成 CL 错误码与日志行；D3D10 设备的引用与事件查询的同步状态 |
| `src/gallium/frontends/rusticl/api/platform.rs` | `clGetDeviceIDsFromD3D10KHR` 与 `clGetDeviceIDsFromDX9MediaAdapterKHR` |
| `src/gallium/frontends/rusticl/api/context.rs` | 上下文属性与上下文查询 |
| `src/gallium/frontends/rusticl/api/memory.rs` | D3D10 的三个建对象入口、两项查询与取得、释放 |
| `src/gallium/frontends/rusticl/core/d3d_share.rs` | 三种 D3D 互操作共用的登记表与取得状态 |
| `src/gallium/frontends/rusticl/rusticl_dx9.h` | 适配器类型、设备集、LUID 字节序、多项选择、上下文属性互斥与上下文 LUID 的判定；只依赖标准头，主机单测包含它 |
| `src/gallium/frontends/rusticl/rusticl_dx9.c` | COM 调用：取适配器 LUID 的两支、加减 COM 引用；只在 Windows 编 |
| `src/gallium/frontends/rusticl/core/dx9.rs` | 判定结果换成 CL 错误码与日志行；D3D9 适配器的引用 |
| `src/gallium/frontends/rusticl/rusticl_dx9_test.c` | 判定、多项选择与 COM 取 LUID 的主机单测 |

逐项的文件清单见[参考 › 实现位置](reference.md#实现位置)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：D3D10 与 D3D9 内存对象、取得与释放的判定次序、同步与已知限制。
- [platform.md](platform.md)：OpenCL 规范、D3D10、D3D9Ex 与 D3DKMT 的外部规则与出处。
- [reference.md](reference.md)：对外接口、开关、上下文属性、格式表与拒绝原因的日志行。
- [testing.md](testing.md)：测试程序 `clinterop` 的用法、每项的判据、跳过条件与验证记录。
