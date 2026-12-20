---
id: CMP-FEAT-D3D11
title: D3D11 互操作
paths:
  - mesa:src/gallium/frontends/rusticl/rusticl_d3d11.h
  - mesa:src/gallium/frontends/rusticl/rusticl_d3d11.c
  - mesa:src/gallium/frontends/rusticl/core/d3d11.rs
  - mesa:src/gallium/frontends/rusticl/api/memory.rs
  - mesa:src/gallium/frontends/rusticl/api/platform.rs
---
# D3D11 互操作

让 OpenCL 使用 D3D11 的缓冲、二维纹理与三维纹理：带 NT 共享标志的单子资源二维纹理经 NT 共享句柄与 D3D 用户态驱动共享（零拷贝），其余资源在 acquire 与 release 时拷贝。

## 职责

- 负责：`cl_khr_d3d11_sharing`。经 NT 共享句柄与 D3D 用户态驱动共享资源；零拷贝打不开的二维纹理缺省走 GPU 影子（`RUSTICL_D3D11_GPU_SHADOW=0` 时退回 CPU 暂存），影子建不成或导入失败以及缓冲、三维纹理走 CPU 暂存（第一期，见[设计 › 拷贝式影子](design.md#拷贝式影子)）。
- 不负责：D3D 侧的句柄创建、打开校验与跨进程同步，归 [跨进程共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）。
- 不负责：注册值写进哪个 INF，归 [ICD 注册](../../opencl-reg/icd/README.md)（`CMP-REG-ICD`）。
- 依赖：`CMP-RCL`。rusticl 要先能建上下文与内存对象，共享的资源才有落脚处。
- 依赖：`D3D-RES-SHR`。NT 共享句柄由 D3D 侧创建与校验，OpenCL 这一侧只按句柄打开。

## 开关

`cl_khr_d3d11_sharing` 在 Windows 上缺省报，共享路径已在开发板判过。不需要设环境变量：

```
clGetPlatformInfo(CL_PLATFORM_EXTENSIONS) 里含 cl_khr_d3d11_sharing
```

- 只在 Windows 上认这个开关，非 Windows 三项 D3D 共享扩展都不报（D3D 的 COM 与句柄只在 Windows 上有）。
- 缺省值在 `rusticl_sharing_defaults.h` 的纯函数里，Rust 侧在 `clGetPlatformIDs` 建平台时取一次；`clGetExtensionFunctionAddress` 早于建平台被调用时，在那一刻取，见 `src/gallium/frontends/rusticl/core/platform.rs`。
- 恢复手段：环境变量 `RUSTICL_FEATURES` 仍认 `d3d11`，写成 `d3d11=0` 关掉这一项：

  ```
  RUSTICL_FEATURES=d3d11=0
  ```

  写 `d3d11` 或 `d3d11=1` 与不设相同。生效时机与上面相同：每个进程只读一次，改完要重启进程。
- 显式写了这一项时向 stderr 写一行（不设时不写）：

  ```
  rusticl: RUSTICL_FEATURES=d3d11: the sharing extension is reported, resources other than single subresource 2D textures with D3D11_RESOURCE_MISC_SHARED_NTHANDLE are copied at acquire and release
  rusticl: RUSTICL_FEATURES=d3d11=0: the sharing extension is turned off
  ```

- 报的扩展名与版本：`cl_khr_d3d11_sharing` 1.0.0 `[SDK: include/CL/cl_d3d11.h:64-69]`。
- 扩展报出之后，`clGetExtensionFunctionAddress` 才给出这组扩展的入口。没报时按未知名字回空指针。加载器不导出这几个名字，取入口只有这一条路。

为什么缺省打开：D3D11 共享的一组判据已在开发板通过，缺省报告与实际可用的范围一致，D3D11 应用不设环境变量就能用。按规范，不带共享标志的资源、缓冲与三维纹理也收下：带 NT 共享标志的单子资源二维纹理零拷贝，其余在 acquire 与 release 时拷贝，结果相同、慢一些。取舍见 [design.md](design.md#设计选择)。

## 设备匹配

`clGetDeviceIDsFromD3D11KHR` 把 D3D11 的设备对上本平台的 OpenCL 设备，只按适配器 LUID 比：

| 步 | 做什么 |
|---|---|
| 1 | 应用给出设备源与对象：`CL_D3D11_DEVICE_KHR` 配 `ID3D11Device`，`CL_D3D11_DXGI_ADAPTER_KHR` 配 `IDXGIAdapter` |
| 2 | 驱动从对象取适配器 LUID：设备先 `QueryInterface` 到 `IDXGIDevice` 再 `GetAdapter`，适配器直接 `GetDesc` |
| 3 | 适配器 LUID 的 8 字节与每台 OpenCL 设备的 `CL_DEVICE_LUID_KHR` 逐字节比 |
| 4 | 相同的那台就是结果；没有相同的回 `CL_DEVICE_NOT_FOUND` |

- 两边的 8 字节是同一个适配器 LUID 的两种取法。OpenCL 设备报的 LUID 取自打开适配器时用的那个值，与 Vulkan 驱动写进 `deviceLUID` 的是同一份，见 `src/gallium/drivers/panfrost/pan_screen.c`。
- LUID 的字节序：低 32 位在前，高 32 位在后，按小端写。写反了两边就永远对不上。
- 一个适配器只有一台 OpenCL 设备，`CL_PREFERRED_DEVICES_FOR_D3D11_KHR` 与 `CL_ALL_DEVICES_FOR_D3D11_KHR` 回同一台设备。设备集只用来校验取值，不改变结果。
- 全 0 的 LUID 表示没有适配器，按 `CL_INVALID_D3D11_DEVICE_KHR` 拒绝。
- 报扩展不按设备挑：在 Windows 上开了开关就报，入口也照给。设备没有 LUID 时（例如电脑上的 llvmpipe 档）`clGetDeviceIDsFromD3D11KHR` 按 LUID 找不到设备，回 `CL_DEVICE_NOT_FOUND`。

## 上下文

建上下文时用属性 `CL_CONTEXT_D3D11_DEVICE_KHR` 把 D3D11 设备交给本实现，值是 `ID3D11Device` 指针：

- 本实现取一次 COM 引用，上下文销毁时放掉。应用在建完上下文之后自己 `Release` 这台设备不影响本实现。
- 开关没开时这个属性名不被接受，`clCreateContext` 回 `CL_INVALID_PROPERTY` 并写一行原因。
- 属性值为 NULL（属性的缺省值）时等于没指定 D3D11 设备，上下文仍然正常建立。
- D3D11 设备要与上下文的每台 OpenCL 设备在同一个适配器上（按适配器 LUID 比，与设备匹配同一判据），否则回 `CL_INVALID_D3D11_DEVICE_KHR` 并写一行原因。不报 LUID 的设备（电脑上的 llvmpipe 档）因此无法创建带 D3D11 设备的上下文。
- 同时指定 OpenGL 互操作（`CL_GL_CONTEXT_KHR` 非空）时回 `CL_INVALID_OPERATION`。

`clGetContextInfo` 只认 `CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR`，恒为 `CL_TRUE`，按规范原意：带共享标志的资源比不带的快（本实现里带 NT 共享标志的单子资源二维纹理零拷贝，其余要拷） `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3921-3929]`；开关没开时与不认识的查询项一样回 `CL_INVALID_VALUE`。`CL_CONTEXT_D3D11_DEVICE_KHR` 只是建上下文的属性名，不是查询项，回 `CL_INVALID_VALUE`；应用经 `CL_CONTEXT_PROPERTIES` 读回建上下文时给的设备。两种拒绝都写一行原因。条款见[参考 › 上下文属性](reference.md#上下文属性)。

## 已实现的入口

| 入口 | 状态 | 写在哪 |
|---|---|---|
| `clGetDeviceIDsFromD3D11KHR` | 已实现 | 本文[设备匹配](#设备匹配) |
| `clCreateFromD3D11Texture2DKHR` | 已实现。带 NT 共享标志的单子资源纹理取 NT 共享句柄后走外部内存的导入路径（零拷贝）；其余（不带标志、旧式 `MISC_SHARED`、多 mip 或多层里的一个子资源）缺省走 GPU 影子（影子建不成或导入失败，或设 `RUSTICL_D3D11_GPU_SHADOW=0` 时退到 CPU 暂存） | [参考 › clCreateFromD3D11Texture2DKHR](reference.md#clCreateFromD3D11Texture2DKHR) |
| `clCreateFromD3D11BufferKHR`、`clCreateFromD3D11Texture3DKHR` | 已实现，走 CPU 暂存：D3D 用户态驱动不共享缓冲与三维纹理，经 `STAGING` 资源与主机缓冲在 acquire 与 release 时拷贝 | [参考 › 缓冲与三维纹理](reference.md#缓冲与三维纹理) |
| `clEnqueueAcquireD3D11ObjectsKHR`、`clEnqueueReleaseD3D11ObjectsKHR` | 已实现 | 本文[同步](#同步) |
| `CL_MEM_D3D11_RESOURCE_KHR`、`CL_IMAGE_D3D11_SUBRESOURCE_KHR` 两项查询 | 已实现 | [参考 › 内存对象与图像的查询](reference.md#内存对象与图像的查询) |

## 同步

`CL_CONTEXT_INTEROP_USER_SYNC` 为真时，acquire 与 release 的同步全部由应用做，实现不建栅栏。为假时按下面的顺序选一条路：

1. 每个上下文第一次 acquire 时建一次可共享的 acquire 栅栏；每个 CL 队列第一次 release 时为它建一个可共享的 release 栅栏。D3D11 一侧用 `ID3D11Device5::CreateFence` 建并取 NT 句柄，CL 一侧导入同一个栅栏：acquire 栅栏在上下文里每台 CL 设备上各导入一份，release 栅栏在它所属队列的设备上导入。每个栅栏只有一个信号方：acquire 栅栏只由 D3D11 的立即上下文推点，release 栅栏只由它所属的队列推点，同一上下文的几个队列各自 release 时互不等待。栅栏随上下文销毁。
2. acquire 时 D3D11 一侧把 acquire 栅栏推到一个点，CL 的提交在 GPU 侧等这个点；release 时 CL 的提交把本队列的 release 栅栏推到下一个点，D3D11 一侧在应用此后的命令之前等它。两步都只排队，不阻塞 CPU。对 D3D11 立即上下文的调用都在应用调用 acquire 或 release 的线程上、入口返回之前完成，不放进 rusticl 的队列工作线程，见[设计 › 线程归属](design.md#线程归属)。
3. 无法获得 `ID3D11Device5` 或 `ID3D11DeviceContext4`、acquire 栅栏建不成时，退回事件查询：D3D11 立即上下文 `Flush` 加一个 `D3D11_QUERY_EVENT`，CPU 等到完成为止。退回时写一行日志，写失败的调用与返回值。
4. 共享栅栏建成、但某台 CL 设备导入不了 acquire 栅栏时，不退回事件查询：这台设备上的 acquire 照样由 D3D11 推点，改由队列工作线程在 CPU 上等 acquire 栅栏到点，应用线程不等；别的设备不受影响。某个队列取不到 release 栅栏（表满、建或导入失败）时，只这次 release 在应用线程上等本队列此前提交的工作做完再返回。

拷贝式对象（GPU 影子与 CPU 暂存）的拷贝插在同步里，三条路都插：acquire 时 D3D11 一侧的拷入排在 `Signal` 或事件查询之前，CPU 暂存的对象在 acquire 命令执行时写进 CL 对象；release 时 CPU 暂存的读回排成一条内部命令、排在本命令之前，只依赖本队列此前提交的工作，应用线程等它做完就持锁拷回（GPU 影子排在 `Wait` 之后），随后入口返回，release 事件在拷回之后才完成。等待表（`event_wait_list`）由队列消化，入口不等它：等待表里有应用在入口返回之后才置位的用户事件时，等它等于自己等自己。`CL_MEM_READ_ONLY` 的对象不拷回。做法见[设计 › 拷贝式影子](design.md#拷贝式影子)与[设计 › 线程归属](design.md#线程归属)。

第一次选路时写一行日志，说明这次走的是哪一条。两条路的做法、代价与依据见[设计 › acquire 与 release 的同步](design.md#acquire%20与%20release%20的同步)。

开发板上未验证实际走哪条路：判据与记录在[测试](testing.md)。D3D 用户态驱动最高报 D3D11.1 接口，D3D11 运行时能不能在它上面给出可用的栅栏未在开发板上确认 `[推断]`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/rusticl/rusticl_d3d11.h` | 设备源、设备集、LUID 字节序、维度与入口、用法、多重采样、子资源号与格式表的判定；资源选路、子资源号解成 mip 与层、紧排大小与按行重排；只依赖标准头，主机单测包含它 |
| `src/gallium/frontends/rusticl/rusticl_d3d11.c` | COM 调用：取适配器 LUID、加减 COM 引用、取资源描述、取与关 NT 共享句柄、建与毁共享栅栏、栅栏上的点计数与锁；建 GPU 影子与 `STAGING`、立即上下文上的拷入拷出与 `Map`；只在 Windows 编 |
| `src/gallium/frontends/rusticl/core/d3d11.rs` | 判定结果换成 CL 错误码与日志行；同步的选路、各队列的 release 栅栏表、GPU 等待与信号；资源的选路日志、影子与暂存对象的生命期、持锁的拷入拷出 |
| `src/gallium/frontends/rusticl/api/memory.rs` | 三个建档入口、两项查询与 acquire、release |
| `src/gallium/frontends/rusticl/api/platform.rs`、`api/context.rs` | `clGetDeviceIDsFromD3D11KHR`、上下文属性与两项上下文查询 |

逐项的文件清单见[参考 › 实现位置](reference.md#实现位置)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：D3D11 互操作的做法与设计选择。
- [platform.md](platform.md)：只属于本模块的外部规则：OpenCL 规范、D3D11 与 DXGI 的要求。
- [reference.md](reference.md)：对外接口、开关、上下文属性与拒绝原因的日志行。
- [testing.md](testing.md)：测试程序与验证记录。
