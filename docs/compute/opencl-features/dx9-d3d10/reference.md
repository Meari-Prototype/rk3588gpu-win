# D3D9 媒体表面与 D3D10 共享的参考

- 文档号：`CMP-FEAT-DX9`。

本文件写 `cl_khr_dx9_media_sharing` 与 `cl_khr_d3d10_sharing` 的对外接口、开关、上下文属性与日志行。做法与理由见 [README.md](README.md) 与 [design.md](design.md)，外部规则与出处见 [platform.md](platform.md)，测试程序与逐项判据见 [testing.md](testing.md)。

## 报的扩展

| 扩展 | 版本 | 报的条件 |
|---|---|---|
| `cl_khr_dx9_media_sharing` | 1.0.0 | 在 Windows 上缺省报出；`RUSTICL_FEATURES=dx9=0` 关掉 |
| `cl_khr_d3d10_sharing` | 1.0.0 | 在 Windows 上缺省报出；`RUSTICL_FEATURES=d3d10=0` 关掉 |

缺省报出：共享资源零拷贝，其余形状走拷贝式路径，见 [README.md](README.md#D3D10%20的开关) 与 [design.md](design.md#资源走哪条路（拷贝式路径）)。

报扩展不按设备挑：同一个平台上每台设备都报，入口也照给。设备没有 LUID 时（例如电脑上的 llvmpipe 档）`clGetDeviceIDsFromD3D10KHR` 在那台设备上回 `CL_DEVICE_NOT_FOUND`。

## 取入口

这组名字是 ICD 加载器按名单拦截的 ICD-aware 扩展函数：经加载器（`OpenCL.dll`）取地址时，得到的是加载器自己的跳板，不是实现的指针。跳板把调用经分发表转回实现，分发表里这六个名字的表项按名字向实现查询（cl_khr_icd2 的 `clIcdGetFunctionAddressForPlatformKHR`）。直接取地址的那条路（`clGetExtensionFunctionAddress` 与 `clGetExtensionFunctionAddressForPlatform` 对加载器拦截名单之外的名字）按开关给指针：

```c
clGetDeviceIDsFromD3D10KHR_fn f = (clGetDeviceIDsFromD3D10KHR_fn)
    clGetExtensionFunctionAddressForPlatform(platform, "clGetDeviceIDsFromD3D10KHR");
```

- 开关没开时取地址回空指针。
- 开关开着时，六个入口都能取到：`clGetDeviceIDsFromD3D10KHR`、`clCreateFromD3D10BufferKHR`、`clCreateFromD3D10Texture2DKHR`、`clCreateFromD3D10Texture3DKHR`、`clEnqueueAcquireD3D10ObjectsKHR`、`clEnqueueReleaseD3D10ObjectsKHR`。它们也都装在 ICD 分发表里，经加载器跳板进来的调用来回都能到入口。
- 开关没开时，经加载器跳板进来的调用由入口自身拒绝并写日志（错误码 `CL_INVALID_OPERATION`，与加载器对空表项的取值相同），见下面"日志行"。

`cl_khr_dx9_media_sharing` 的四个名字（`clGetDeviceIDsFromDX9MediaAdapterKHR`、`clCreateFromDX9MediaSurfaceKHR`、`clEnqueueAcquireDX9MediaSurfacesKHR`、`clEnqueueReleaseDX9MediaSurfacesKHR`）也在这个拦截名单里。开关打开时，四个入口都能取到，也都装在 ICD 分发表里；开关没开时取地址回空指针，经跳板进来的调用由入口自身拒绝并写日志（错误码与加载器对空表项的取值相同），见 [D3D9 的日志行](#d3d9-的日志行)。

## 接口

| 入口 | 状态 | 作用 |
|---|---|---|
| `clGetDeviceIDsFromD3D10KHR` | 已实现 | 把 D3D10 的设备或 DXGI 适配器对上本平台的 OpenCL 设备 |
| `clCreateFromD3D10Texture2DKHR` | 已实现 | 由 D3D10 的共享二维纹理建图像对象 |
| `clCreateFromD3D10BufferKHR`、`clCreateFromD3D10Texture3DKHR` | 已实现（按设计拒绝） | 参数检查之后回 `CL_INVALID_D3D10_RESOURCE_KHR`：建侧不共享缓冲与三维纹理 |
| `clEnqueueAcquireD3D10ObjectsKHR`、`clEnqueueReleaseD3D10ObjectsKHR` | 已实现 | 把对象交给 OpenCL 使用与交回 D3D10 |

### clGetDeviceIDsFromD3D10KHR

```c
cl_int clGetDeviceIDsFromD3D10KHR(
    cl_platform_id platform,
    cl_d3d10_device_source_khr d3d_device_source,
    void *d3d_object,
    cl_d3d10_device_set_khr d3d_device_set,
    cl_uint num_entries,
    cl_device_id *devices,
    cl_uint *num_devices);
```

| 参数 | 取值 | 说明 |
|---|---|---|
| `d3d_device_source` | `CL_D3D10_DEVICE_KHR`（0x4010） | `d3d_object` 是 `ID3D10Device` 指针 |
| | `CL_D3D10_DXGI_ADAPTER_KHR`（0x4011） | `d3d_object` 是 `IDXGIAdapter` 指针 |
| `d3d_device_set` | `CL_PREFERRED_DEVICES_FOR_D3D10_KHR`（0x4012） | 与下一种结果相同 |
| | `CL_ALL_DEVICES_FOR_D3D10_KHR`（0x4013） | 与上一种结果相同 |
| `num_entries` | 0 及以上 | `devices` 为空时不使用；非空时至少为 1，只写一台，多出来的位置不动 |
| `devices` | 可为空 | 空时不写设备表 |
| `num_devices` | 可为空 | 空时不写台数 |

匹配只按适配器 LUID，见 [README.md](README.md#d3d10-的设备匹配)。`num_devices` 回 1，`devices` 里是那一台设备。

设备源的取法：`ID3D10Device` 先 `QueryInterface(IID_IDXGIDevice)`，再 `IDXGIDevice::GetAdapter` 与 `IDXGIAdapter::GetDesc`；`IDXGIAdapter` 直接 `GetDesc`。这一段与 D3D11 的 `rusticl_d3d11_adapter_luid` 共用，失败原因里的接口名因此写 `ID3D11Device::QueryInterface(IDXGIDevice) failed` 一类文字，与 D3D11 的日志逐句相同。

错误码：

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_PLATFORM` | `platform` 不是本平台的平台 |
| `CL_INVALID_VALUE` | 设备源或设备集不是上表的取值；`devices` 与 `num_devices` 都为空；`num_entries` 为 0 而 `devices` 非空 |
| `CL_INVALID_D3D10_DEVICE_KHR`（-1002） | `d3d_object` 为空；COM 调用失败；适配器 LUID 全为 0 |
| `CL_DEVICE_NOT_FOUND` | 没有设备的 LUID 与这个适配器相同 |

错误表依据 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2817-2833]`。该表没有为 COM 失败与空对象给专门的码，本实现按 D3D11 那一支的同一做法回 `CL_INVALID_D3D10_DEVICE_KHR` 并写原因。

## 由 D3D10 的资源建对象

```c
cl_mem clCreateFromD3D10BufferKHR(
    cl_context context,
    cl_mem_flags flags,
    ID3D10Buffer *resource,
    cl_int *errcode_ret);

cl_mem clCreateFromD3D10Texture2DKHR(
    cl_context context,
    cl_mem_flags flags,
    ID3D10Texture2D *resource,
    cl_uint subresource,
    cl_int *errcode_ret);

cl_mem clCreateFromD3D10Texture3DKHR(
    cl_context context,
    cl_mem_flags flags,
    ID3D10Texture3D *resource,
    cl_uint subresource,
    cl_int *errcode_ret);
```

| 参数 | 取值 | 说明 |
|---|---|---|
| `flags` | `0`、`CL_MEM_READ_ONLY`、`CL_MEM_WRITE_ONLY`、`CL_MEM_READ_WRITE` | 0 按 `CL_MEM_READ_WRITE`；带主机指针的三个标志不收 |
| `resource` | 活着的 D3D10 资源 | 必须按 `D3D10_RESOURCE_MISC_SHARED` 或 `_SHARED_KEYEDMUTEX` 建；要由上下文那台设备建 |
| `subresource` | 二维、三维纹理的子资源号 | `mip + array 层 × MipLevels`（`D3D10CalcSubresource`）；出界回 `CL_INVALID_VALUE` |

二维纹理那条按 `CL_MEM_OBJECT_IMAGE2D` 建图像对象，宽高与 OpenCL 格式取自资源；缓冲与三维纹理在参数检查之后回 `CL_INVALID_D3D10_RESOURCE_KHR`。判定次序与理由见 [design.md](design.md#判定次序)。

错误码：

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_CONTEXT` | `context` 不是有效的上下文 |
| `CL_INVALID_VALUE` | `flags` 不是上表的取值；子资源号不是该资源的有效下标 |
| `CL_INVALID_D3D10_RESOURCE_KHR`（-1003） | 上下文不是按 `CL_CONTEXT_D3D10_DEVICE_KHR` 建的；资源不是该设备建的（三个入口都判）；是一维或立方体纹理；多重采样；带 `D3D10_USAGE_IMMUTABLE` 的缓冲、二维纹理或三维纹理；同一子资源已建过对象；零拷贝那份资源取不到全局共享句柄或句柄高 32 位不为 0；拷贝式那份无法创建 STAGING 资源。不带共享标志、多 mip、多层、缓冲与三维纹理都收（走拷贝式路径） |
| `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` | 资源的 DXGI 格式不在下表，或换成 OpenCL 格式后设备不支持 |
| `CL_INVALID_OPERATION` | 上下文里没有支持图像的设备 |
| `CL_OUT_OF_HOST_MEMORY` | 主机侧分配失败 |

`CL_INVALID_D3D10_RESOURCE_KHR` 的行依据规范的两个错误表 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1904-1909、4912-4923]；不带共享标志的资源经 CPU 暂存拷贝是规范允许的做法（Issues 第 2 条同理），零拷贝只留给带共享标志的单子资源二维纹理，见 [design.md](design.md#资源走哪条路（拷贝式路径）)。

## D3D10 的图像格式

只收下表 7 种 DXGI 格式，换成对应的 OpenCL 通道顺序与通道类型。表取自 Vulkan 驱动的线性导入表，去掉 OpenCL 没有合法格式的 `B5G5R5A1_UNORM` [参考: src/panfrost/vulkan/panvk_ext_mem_win32.h 的 `panvk_ext_mem_win32_formats`]：

| DXGI 格式 | 原值 | OpenCL 通道顺序 | OpenCL 通道类型 |
|---|---|---|---|
| `DXGI_FORMAT_B8G8R8A8_UNORM` | 87 | `CL_BGRA` | `CL_UNORM_INT8` |
| `DXGI_FORMAT_B8G8R8A8_UNORM_SRGB` | 91 | `CL_sBGRA` | `CL_UNORM_INT8` |
| `DXGI_FORMAT_R8G8B8A8_UNORM` | 28 | `CL_RGBA` | `CL_UNORM_INT8` |
| `DXGI_FORMAT_R8G8B8A8_UNORM_SRGB` | 29 | `CL_sRGBA` | `CL_UNORM_INT8` |
| `DXGI_FORMAT_R10G10B10A2_UNORM` | 24 | `CL_ABGR` | `CL_UNORM_INT_2_101010_EXT` |
| `DXGI_FORMAT_R16G16B16A16_FLOAT` | 10 | `CL_RGBA` | `CL_HALF_FLOAT` |
| `DXGI_FORMAT_B5G6R5_UNORM` | 85 | `CL_RGB` | `CL_UNORM_SHORT_565` |

与 D3D11 共用同一张表：两个 API 交来的资源都是 DXGI 格式，能导入的格式是同一批。每行换成哪个 OpenCL 格式、为什么这样换，见 [D3D11 互操作 › 图像格式](../d3d11-sharing/reference.md#图像格式)。

`B5G6R5_UNORM`（85）配 `CL_RGB + CL_UNORM_SHORT_565` 合法，但 rusticl 的格式表没有启用这一对，设备报不出这个格式，这一行的资源在"设备支持格式"一步按 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 拒绝。

## D3D10 的查询

| 查询 | 查询项 | 回什么 | 类型 |
|---|---|---|---|
| `clGetMemObjectInfo` | `CL_MEM_D3D10_RESOURCE_KHR`（0x4015） | 建对象时的 `ID3D10Resource` 指针，对象持有它的一份引用 | `ID3D10Resource *` |
| `clGetImageInfo` | `CL_IMAGE_D3D10_SUBRESOURCE_KHR`（0x4016） | 建对象时给的子资源号 | `cl_uint` |

- 对象不是由 `clCreateFromD3D10*` 建的、或不是图像对象时，回 `CL_INVALID_D3D10_RESOURCE_KHR` 并写一行原因 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6844-6850、4737-4742]。
- 开关没开时这两项不是支持的查询项，回 `CL_INVALID_VALUE` 并写一行原因。

## D3D10 的取得与释放

`clEnqueueAcquireD3D10ObjectsKHR` 与 `clEnqueueReleaseD3D10ObjectsKHR` 的签名与 D3D11 的同名入口相同。`num_objects` 为 0 且 `mem_objects` 为 NULL 时什么也不做、回 `CL_SUCCESS`，应用要了事件时照样排一条空命令。

| 情况 | 错误码 |
|---|---|
| `num_objects` 为 0 而 `mem_objects` 不为 NULL，或大于 0 而为 NULL | `CL_INVALID_VALUE` |
| 队列的上下文没带 D3D10 设备 | `CL_INVALID_CONTEXT` |
| 对象不是按 D3D10 共享纹理建的 | `CL_INVALID_MEM_OBJECT` |
| 重复 acquire，或同一个对象在 `mem_objects` 里出现两次 | `CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR`（-1004） |
| 未 acquire 就 release | `CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR`（-1005） |
| 未 acquire 就把对象交给内核命令 | `CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR` |

前两行的依据是两个入口的错误表 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7244-7263、7326-7345]；两个专用码的取值见 `[SDK: include/CL/cl_d3d10.h:75-78]`。

同步按上下文选定的路径做，只有两种：

| `sync path` | 什么时候 | 做法 |
|---|---|---|
| `user sync` | 上下文属性 `CL_CONTEXT_INTEROP_USER_SYNC` 为 `CL_TRUE` | 实现不做同步，只记账 |
| `event query` | 其余情况 | acquire 在应用线程上对 D3D10 设备 `Flush`、`End` 一个 `D3D10_QUERY_EVENT` 并轮询 `GetData` 到完成；release 等 CL 队列排空 |

第一次 acquire 时选定路径并写一行说明；`D3D10_QUERY_EVENT` 与 `GetData` 的依据见 [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\ne-d3d10-d3d10_query.md:57-59]、[参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d10-id3d10asynchronous-getdata.md:90-96]。

## 上下文属性

| 属性 | 取值 | 说明 |
|---|---|---|
| `CL_CONTEXT_D3D10_DEVICE_KHR`（0x4014） | `ID3D10Device` 指针 | 可选，缺省值 NULL。非 NULL 时本实现取一次 COM 引用，上下文销毁时放掉 |

`clCreateContext`（与 `clCreateContextFromType`）对这一项的判定：

| 情况 | 结果 |
|---|---|
| 开关没开 | `CL_INVALID_PROPERTY`，写一行原因 |
| 属性值为 NULL | 等于没指定 D3D10 设备，上下文仍然正常建立 |
| 同时带非空的 `CL_CONTEXT_D3D11_DEVICE_KHR` | `CL_INVALID_OPERATION`，写一行原因 |
| 同时带非空的 `CL_GL_CONTEXT_KHR` | `CL_INVALID_OPERATION`，写一行原因 |
| D3D10 设备的适配器 LUID 与某台 OpenCL 设备的 `CL_DEVICE_LUID_KHR` 不同，或 OpenCL 设备不报 LUID | `CL_INVALID_D3D10_DEVICE_KHR`，写一行原因（取值是 D3D10 设备的 LUID） |

互斥两项在上表按 D3D11、OpenGL 的顺序先判，之后才判适配器 LUID。依据 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3472-3481]`。

## 上下文查询

| 查询项 | 回什么 | 类型 |
|---|---|---|
| `CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR`（0x402C） | `CL_TRUE` | `cl_bool` |

`CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR` 恒为 `CL_TRUE`：本实现没有第二条非共享的入口，接收共享资源才能保证两侧看到同一份数据。这一项只在开关打开（扩展报出）时认；开关没开时与不认识的查询项一样回 `CL_INVALID_VALUE`，日志写 `clGetContextInfo: param_name = <查询项的值> rejected`。条款见 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3908-3918]`。

`CL_CONTEXT_D3D10_DEVICE_KHR` 不是查询项，`clGetContextInfo` 回 `CL_INVALID_VALUE` 并写一行原因。扩展规范只把它列为 `clCreateContext` 的属性名 `[参考: ext-src\opencl-docs\api\cl_khr_d3d10_sharing.asciidoc:39-42]`，`clGetContextInfo` 的查询项表里没有它 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3936-3946]`；`cl_d3d10.h` 把它列在 `cl_context_info` 之下，那是头文件的分组。应用读回建上下文时给的设备用 `CL_CONTEXT_PROPERTIES`。

## 日志行

拒绝时向 stderr 写一行，内容是对象名、字段名、取值与原因。同一个原因只在第一次与每第 1000 次写，之后只计数：

```
rusticl: clGetDeviceIDsFromD3D10KHR: d3d_device_source = 16400 rejected: device source is neither CL_D3D10_DEVICE_KHR nor CL_D3D10_DXGI_ADAPTER_KHR (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: d3d_object = 0 rejected: D3D10 device object is NULL (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: d3d_device_set = 0 rejected: device set is neither CL_PREFERRED_DEVICES_FOR_D3D10_KHR nor CL_ALL_DEVICES_FOR_D3D10_KHR (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: adapter LUID = 16400 rejected: adapter LUID is all zero (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: adapter LUID = 44122 rejected: no device on this platform reports this adapter LUID (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: devices = 0 rejected: devices and num_devices are both NULL (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: num_entries = 0 rejected: num_entries is 0 while devices is not NULL (count 1)
rusticl: clGetDeviceIDsFromD3D10KHR: RUSTICL_FEATURES = 0 rejected: cl_khr_d3d10_sharing is not enabled (RUSTICL_FEATURES=dx9 does not contain d3d10) (count 1)
rusticl: clGetContextInfo: param_name = 16428 rejected: cl_khr_d3d10_sharing is not enabled (RUSTICL_FEATURES does not contain d3d10) (count 1)
rusticl: clGetContextInfo: param_name = 16404 rejected: CL_CONTEXT_D3D10_DEVICE_KHR is a clCreateContext property, not a clGetContextInfo query; read CL_CONTEXT_PROPERTIES (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D10_DEVICE_KHR = 2214170670864 rejected: cl_khr_d3d10_sharing is not enabled, set RUSTICL_FEATURES=d3d10 (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D10_DEVICE_KHR adapter LUID = 44121 rejected: the OpenCL device reports no adapter LUID, so it cannot share resources with any D3D10 device (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D10_DEVICE_KHR adapter LUID = 44122 rejected: the D3D10 device is on another adapter than the OpenCL device (adapter LUIDs differ) (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D11_DEVICE_KHR = 2214170670864 rejected: D3D10 interoperability (CL_CONTEXT_D3D10_DEVICE_KHR) and D3D11 interoperability (CL_CONTEXT_D3D11_DEVICE_KHR) are both specified (count 1)
rusticl: clCreateContext: CL_GL_CONTEXT_KHR = 1 rejected: D3D10 interoperability (CL_CONTEXT_D3D10_DEVICE_KHR) and OpenGL interoperability are both specified (count 1)
```

- 字段名带 `adapter LUID` 的行分两种：取 LUID 失败（COM 调用失败、LUID 全为 0）时，取值是设备源类型（`CL_D3D10_DEVICE_KHR` 是 16400，`CL_D3D10_DXGI_ADAPTER_KHR` 是 16401）；匹配阶段（`no device on this platform reports...` 或两台适配器不同）时，取值是这个 LUID 的 8 字节按有符号整数，开发板实测的 `00000000:0000ac59` 是 44121。
- 设备源与对象一行的取值是那个参数的数值；设备集的取值是传给 `clGetDeviceIDsFromD3D10KHR` 的值。
- 上下文属性一行的取值是属性原值：设备指针或 GL 上下文的整数。

### 建对象、取得与释放的日志行

```
rusticl: clCreateFromD3D10Texture2DKHR: RUSTICL_FEATURES = 0 rejected: cl_khr_d3d10_sharing is not enabled (RUSTICL_FEATURES=(none) does not contain d3d10) (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: CL_CONTEXT_D3D10_DEVICE_KHR = 0 rejected: the context was not created with a D3D10 device, so the resource is not from its D3D10 device (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: d3d10_resource = 0 rejected: D3D10 resource pointer is NULL (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: resource dimension = 1 rejected: D3D10 buffers are not shared by the D3D driver, only 2D textures are (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: subresource = 1 rejected: subresource is not a valid subresource index of the resource (mip levels x array layers) (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: misc_flags = 0 rejected: only shared resources can be imported (the resource has neither D3D10_RESOURCE_MISC_SHARED nor D3D10_RESOURCE_MISC_SHARED_KEYEDMUTEX) (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: misc_flags = 4 rejected: a cube texture is a 2D texture array with six layers, only single-layer 2D textures can be shared (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: d3d10_resource = 2214170670864 rejected: the resource was created by another D3D10 device than CL_CONTEXT_D3D10_DEVICE_KHR of the context (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: array_size = 2 rejected: texture has more than one array layer (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: DXGI format = 86 rejected: DXGI format is not in the linear import table (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: GetSharedHandle HRESULT = -2005270526 rejected: IDXGIResource::GetSharedHandle failed (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: shared handle = 4294967296 rejected: the shared handle of the D3D10 resource is wider than 32 bits (a D3DKMT_HANDLE is 32 bits) (count 1)
rusticl: clCreateFromD3D10BufferKHR: D3D10_USAGE = 1 rejected: the D3D10 buffer was created with D3D10_USAGE_IMMUTABLE, its contents cannot be written back (count 1)
rusticl: clCreateFromD3D10Texture2DKHR: D3D10_USAGE = 1 rejected: the D3D10 2D texture was created with D3D10_USAGE_IMMUTABLE, its contents cannot be written back (count 1)
rusticl: clGetMemObjectInfo: CL_MEM_D3D10_RESOURCE_KHR = 2214170670864 rejected: memory object was not created from a D3D10 resource (count 1)
rusticl: clGetImageInfo: CL_IMAGE_D3D10_SUBRESOURCE_KHR = 2214170670864 rejected: memory object was not created from a D3D10 resource (count 1)
rusticl: clEnqueueAcquireD3D10ObjectsKHR: CL_CONTEXT_D3D10_DEVICE_KHR = 0 rejected: the context of the command queue was not created with a D3D10 device (count 1)
rusticl: clEnqueueAcquireD3D10ObjectsKHR: memory object = 2214170670864 rejected: memory object was not created from a D3D10 shared texture (count 1)
rusticl: clEnqueueAcquireD3D10ObjectsKHR: memory object = 2214170670864 rejected: memory object is already acquired (count 1)
rusticl: clEnqueueAcquireD3D10ObjectsKHR: memory object = 2214170670864 rejected: memory object is listed more than once in clEnqueueAcquireD3D10ObjectsKHR (count 1)
rusticl: clEnqueueReleaseD3D10ObjectsKHR: memory object = 2214170670864 rejected: memory object is not acquired (count 1)
rusticl: clEnqueueAcquireD3D10ObjectsKHR: D3D10_QUERY_EVENT HRESULT = -2005270523 rejected: the D3D10 event query did not complete (count 1)
rusticl: cl_khr_d3d10_sharing: event query path selected, acquire blocks the CPU until the D3D10 queue drains and release drains the CL queue
rusticl: cl_khr_d3d10_sharing: CL_CONTEXT_INTEROP_USER_SYNC is CL_TRUE, acquire and release do not sync
rusticl: cl_khr_d3d10_sharing: clEnqueueAcquireD3D10ObjectsKHR: memory object = 2214170670864 count = 1 sync path = event query result = CL_SUCCESS
rusticl: cl_khr_d3d10_sharing: clEnqueueReleaseD3D10ObjectsKHR: memory object = 2214170670864 count = 1 sync path = event query result = CL_SUCCESS
```

- 对象一行的取值是资源或内存对象的指针；资源维度、子资源号、`MiscFlags`、用途与 DXGI 格式的取值是那个字段的数值。
- `GetSharedHandle HRESULT` 一行的取值是 HRESULT 的有符号整数，`DXGI_ERROR_NOT_FOUND`（`0x887A0002`）是 -2005270526；`D3D10_QUERY_EVENT HRESULT` 一行的 `DXGI_ERROR_DEVICE_REMOVED`（`0x887A0005`）是 -2005270523。
- 选路的两行与成功入队的两行不带计数：每个进程只写一次选路，每次成功的 acquire 与 release 各写一行。拒绝时不写成功行。
- 同一资源的同一子资源已建过对象时写两行，字段名分别是 `d3d10_resource` 与 `subresource`，原因都是 `an OpenCL memory object was already created from this subresource`。

## D3D9 的接口

```c
cl_int clGetDeviceIDsFromDX9MediaAdapterKHR(
    cl_platform_id platform,
    cl_uint num_media_adapters,
    cl_dx9_media_adapter_type_khr *media_adapter_type,
    void *media_adapters,
    cl_dx9_media_adapter_set_khr media_adapter_set,
    cl_uint num_entries,
    cl_device_id *devices,
    cl_uint *num_devices);
```

| 参数 | 取值 | 说明 |
|---|---|---|
| `media_adapter_type` | `num_media_adapters` 项的数组 | 每项是 `CL_ADAPTER_D3D9_KHR`（0x2020）、`CL_ADAPTER_D3D9EX_KHR`（0x2021）或 `CL_ADAPTER_DXVA_KHR`（0x2022），各项可以不同 |
| `media_adapters` | `num_media_adapters` 项的数组 | 每项是与类型对应的对象指针：`IDirect3DDevice9`、`IDirect3DDevice9Ex` 或 `IDXVAHD_Device` |
| `media_adapter_set` | `CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR`（0x2023） | 与下一种结果相同 |
| | `CL_ALL_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR`（0x2024） | 与上一种结果相同 |
| `num_entries` | 0 及以上 | `devices` 为空时不使用；非空时至少为 1，只写一台，多出来的位置不动 |
| `devices` | 可为空 | 空时不写设备表 |
| `num_devices` | 可为空 | 空时不写台数 |

匹配只按适配器 LUID，见 [README.md](README.md#d3d9-的适配器类型与设备匹配)。`num_devices` 回 1，`devices` 里是那一台设备。

DXVA 项不参与匹配：本实现取不到它的适配器 LUID。全部项都是 DXVA 时没有设备可回，回 `CL_DEVICE_NOT_FOUND`。

错误码：

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_PLATFORM` | `platform` 不是本平台的平台 |
| `CL_INVALID_VALUE` | `num_media_adapters` 为 0；`media_adapter_type` 或 `media_adapters` 为空；任一项的类型不在上表、对象为空或取不到 LUID；`media_adapter_set` 不是上表取值；`devices` 与 `num_devices` 都为空；`num_entries` 为 0 而 `devices` 非空 |
| `CL_DEVICE_NOT_FOUND` | 没有设备的 LUID 与任何一项相同（含全部项是 DXVA） |

错误表依据 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2695-2718]`。该表把 "media_adapters 里的项无效" 归 `CL_INVALID_VALUE`，空对象与 COM 失败因此也回这个码；`CL_INVALID_DX9_MEDIA_ADAPTER_KHR` 在规范里只用给上下文属性与表面，不用给这个查询入口。

## D3D9 的适配器 LUID

适配器 LUID 的取法有两支：

1. `IDirect3DDevice9::GetCreationParameters` 取 `AdapterOrdinal`，`GetDirect3D` 拿创建它的 `IDirect3D9`，`QueryInterface(IID_IDirect3D9Ex)` 成功后调 `IDirect3D9Ex::GetAdapterLUID`。
2. 取不到 `IDirect3D9Ex` 时（非 Ex 设备），用同一 ordinal 的 `GetAdapterIdentifier` 的 `DeviceName` 调 gdi32 的 `D3DKMTOpenAdapterFromGdiDisplayName`，取 `AdapterLuid` 后立刻 `D3DKMTCloseAdapter`。

两支的前提与实测：

- `IDirect3DDevice9::GetCreationParameters` 与 `GetDirect3D` 在 Ex 与非 Ex 设备上都有 `[参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3ddevice9-getcreationparameters.md:73-75]`、`[参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3ddevice9-getdirect3d.md:52-62]`。
- `Direct3DCreate9` 得到的 `IDirect3D9` 对 `IID_IDirect3D9Ex` 回 `E_NOINTERFACE`（0x80004002）；非 Ex 设备的 `GetDirect3D` 返回的是同一个对象，也回这个码。`Direct3DCreate9Ex` 的对象对该 IID 回 `S_OK`。本机实测。
- 非 Ex 一支的第 1 步：`D3DADAPTER_IDENTIFIER9::DeviceName` 是 `char[32]` 的 ANSI 名字（`\\.\DISPLAY1`），`D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME::DeviceName` 是 `WCHAR[32]`，必须转一次；直接复制得到的是字符间距为 0 的名字，函数回 `STATUS_UNSUCCESSFUL`。本机实测。
- 本机的 `D3DKMTOpenAdapterFromGdiDisplayName` 对 `\\.\DISPLAY1` 取到的 LUID 与 `IDirect3D9Ex::GetAdapterLUID` 相同。本机实测。

`D3DKMTOpenAdapterFromGdiDisplayName` 与 `D3DKMTCloseAdapter` 按名字从 `gdi32.dll` 取，不加静态导入；结构用 Windows SDK 的 `shared\d3dkmthk.h` `[SDK: shared\d3dkmthk.h:2492-2498、2569-2572]`。这个头依赖 `winternl.h` 的 `NTSTATUS`，先包含它。

## D3D9 的上下文属性

| 属性 | 取值 | 说明 |
|---|---|---|
| `CL_CONTEXT_ADAPTER_D3D9_KHR`（0x2025） | `IDirect3DDevice9` 指针 | 可选，缺省值 NULL。非 NULL 时本实现取一次 COM 引用，上下文销毁时放掉 |
| `CL_CONTEXT_ADAPTER_D3D9EX_KHR`（0x2026） | `IDirect3DDevice9Ex` 指针 | 同上 |
| `CL_CONTEXT_ADAPTER_DXVA_KHR`（0x2027） | `IDXVAHD_Device` 指针 | 同上；但值非 NULL 时一律拒绝 |

`clCreateContext`（与 `clCreateContextFromType`）对这三项的判定：

| 情况 | 结果 |
|---|---|
| 开关没开 | `CL_INVALID_PROPERTY`，写一行原因 |
| 属性值为 NULL | 等于没指定适配器，上下文仍然正常建立 |
| 同时指定两个 D3D9 属性 | `CL_INVALID_OPERATION`，写一行原因 |
| 同时带非空的 `CL_CONTEXT_D3D10_DEVICE_KHR`、`CL_CONTEXT_D3D11_DEVICE_KHR` 或 `CL_GL_CONTEXT_KHR` | `CL_INVALID_OPERATION`，写一行原因 |
| `CL_CONTEXT_ADAPTER_DXVA_KHR` 非 NULL | `CL_INVALID_DX9_MEDIA_ADAPTER_KHR`，写一行原因 |
| D3D9 或 D3D9Ex 设备的适配器 LUID 与某台 OpenCL 设备的 `CL_DEVICE_LUID_KHR` 不同，或 OpenCL 设备不报 LUID | `CL_INVALID_DX9_MEDIA_ADAPTER_KHR`，写一行原因（取值是设备的 LUID） |

互斥的判定次序：先三个 D3D9 属性之间，再依次与 D3D10、D3D11、OpenGL 比；之后才判适配器 LUID。依据 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3456-3466]`、`[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3477-3480、3492-3495]`。

## D3D9 的上下文查询

三个 D3D9 上下文键都不是 `clGetContextInfo` 的查询项，查询时回 `CL_INVALID_VALUE` 并写一行原因；开关没开时与不认识的查询项一样回 `CL_INVALID_VALUE`。规范把三者只列为 `clCreateContext` 的属性名 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3275-3291]`，查询项表里没有它们 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3870-3932]`。应用用 `CL_CONTEXT_PROPERTIES` 读回建上下文时给的适配器。

## D3D9 的日志行

拒绝时向 stderr 写一行，内容是对象名、字段名、取值与原因。同一个原因只在第一次与每第 1000 次写，之后只计数：

```
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: media_adapter_type = 16416 rejected: media adapter type is neither CL_ADAPTER_D3D9_KHR, CL_ADAPTER_D3D9EX_KHR nor CL_ADAPTER_DXVA_KHR (count 1)
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: media_adapters = 0 rejected: D3D9 device object is NULL (count 1)
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: media_adapter_set = 0 rejected: media adapter set is neither CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR nor CL_ALL_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR (count 1)
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: adapter LUID = 2624632744416 rejected: CL_ADAPTER_DXVA_KHR is not supported: IDXVAHD_Device has no method to tell which D3D9 adapter it is on, so its adapter LUID cannot be matched (count 1)
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: adapter LUID = 38867 rejected: no device on this platform reports any of the adapter LUIDs (count 1)
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: media_adapter_type = 8226 rejected: no media adapter item corresponds to a device on this platform: every item is CL_ADAPTER_DXVA_KHR, which this implementation does not support (count 1)
rusticl: clGetDeviceIDsFromDX9MediaAdapterKHR: RUSTICL_FEATURES = 0 rejected: cl_khr_dx9_media_sharing is not enabled (RUSTICL_FEATURES=d3d10 does not contain dx9) (count 1)
rusticl: clGetContextInfo: param_name = 8231 rejected: cl_khr_dx9_media_sharing is not enabled (RUSTICL_FEATURES does not contain dx9) (count 1)
rusticl: clGetContextInfo: param_name = 8229 rejected: CL_CONTEXT_ADAPTER_D3D9_KHR is a clCreateContext property, not a clGetContextInfo query; read CL_CONTEXT_PROPERTIES (count 1)
rusticl: clCreateContext: CL_CONTEXT_ADAPTER_D3D9_KHR = 2214170670864 rejected: cl_khr_dx9_media_sharing is not enabled, set RUSTICL_FEATURES=dx9 (count 1)
rusticl: clCreateContext: CL_CONTEXT_ADAPTER_D3D9EX_KHR = 2214170670864 rejected: two D3D9 media adapter properties are both specified; a context can be created on only one media adapter (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D10_DEVICE_KHR = 2214170670864 rejected: D3D9 media adapter interoperability and D3D10 interoperability (CL_CONTEXT_D3D10_DEVICE_KHR) are both specified (count 1)
rusticl: clCreateContext: CL_CONTEXT_ADAPTER_DXVA_KHR = 2624632744416 rejected: CL_ADAPTER_DXVA_KHR is not supported: IDXVAHD_Device has no method to tell which D3D9 adapter it is on, so its adapter LUID cannot be matched (count 1)
rusticl: clCreateContext: CL_CONTEXT_ADAPTER_D3D9_KHR adapter LUID = 38867 rejected: the OpenCL device reports no adapter LUID, so it cannot share resources with any D3D9 device (count 1)
rusticl: clCreateContext: CL_CONTEXT_ADAPTER_D3D9_KHR adapter LUID = 38867 rejected: the D3D9 device is on another adapter than the OpenCL device (adapter LUIDs differ) (count 1)
```

- 字段名带 `adapter LUID` 的行分两种：取 LUID 失败或 DXVA 不支持时，取值是调用方给的设备指针；匹配阶段（原因为 `no device on this platform reports...` 或两台适配器不同）时，取值是这个 LUID 的 8 字节按有符号整数，开发板实测的 `00000000:000097d3` 是 38867，`00000000:00014c6e` 是 85102。
- 类型与设备集一行的取值是传给入口的数值。
- 上下文属性一行的取值是属性原值：应用交进来的设备指针的整数，不是适配器类型。

### 建对象、查询、取得与释放的日志行

```
rusticl: clCreateFromDX9MediaSurfaceKHR: RUSTICL_FEATURES = 0 rejected: cl_khr_dx9_media_sharing is not enabled (RUSTICL_FEATURES=(none) does not contain dx9) (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: media_adapter_type = 8225 rejected: the context was not created with a D3D9 media adapter, so no device in it supports this adapter type (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: media_adapter_type = 8224 rejected: no devices in context that support adapter_type: the context was created with another D3D9 media adapter type (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: media_adapter_type = 8226 rejected: no devices in context that support adapter_type: CL_ADAPTER_DXVA_KHR is not supported (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: surface_info = 0 rejected: surface_info is NULL (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: surface_info->resource = 0 rejected: surface_info->resource is NULL (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: surface = 2214170670864 rejected: IDirect3DSurface9::GetDesc failed (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: surface = 2214170670864 rejected: the surface was created by another D3D9 device than the adapter of the context (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: D3DPOOL = 1 rejected: the D3D9 surface is not in D3DPOOL_DEFAULT; only default-pool resources can be shared (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: D3D9 format = 50 rejected: the D3D9 format is not in the D3D9 share table of this driver (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: D3D9 format = 28 rejected: the DXGI format of this D3D9 format is not in the linear import table of the gallium driver (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: D3D9 format = 842094169 rejected: D3DFMT_YV12 is a three-plane format and the D3D9 driver does not share it; only NV12 is imported, YV12 is not (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: plane = 2 rejected: NV12 has only plane 0 (luma) and plane 1 (chroma) (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: plane = 1 rejected: the D3D9 format is not planar, only plane 0 can be imported (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: shared handle = 0 rejected: only shared resources can be imported (the shared handle of the D3D9 media surface is NULL) (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: shared handle = 4294967296 rejected: the shared handle of the D3D9 media surface is wider than 32 bits (a D3DKMT_HANDLE is 32 bits) (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: surface = 2214170670864 rejected: an OpenCL memory object was already created from this surface plane (count 1)
rusticl: clCreateFromDX9MediaSurfaceKHR: plane = 1 rejected: an OpenCL memory object was already created from this surface plane (count 1)
rusticl: clGetMemObjectInfo: CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR = 2214170670864 rejected: memory object was not created from a D3D9 media surface (count 1)
rusticl: clGetImageInfo: CL_IMAGE_DX9_MEDIA_PLANE_KHR = 2214170670864 rejected: memory object was not created from a D3D9 media surface (count 1)
rusticl: clEnqueueAcquireDX9MediaSurfacesKHR: CL_CONTEXT_ADAPTER_D3D9_KHR = 0 rejected: the context of the command queue was not created with a D3D9 media adapter (count 1)
rusticl: clEnqueueAcquireDX9MediaSurfacesKHR: memory object = 2214170670864 rejected: memory object was not created from a D3D9 media surface (count 1)
rusticl: clEnqueueAcquireDX9MediaSurfacesKHR: memory object = 2214170670864 rejected: memory object is already acquired (count 1)
rusticl: clEnqueueAcquireDX9MediaSurfacesKHR: memory object = 2214170670864 rejected: memory object is listed more than once in clEnqueueAcquireDX9MediaSurfacesKHR (count 1)
rusticl: clEnqueueReleaseDX9MediaSurfacesKHR: memory object = 2214170670864 rejected: memory object is not acquired (count 1)
rusticl: clEnqueueAcquireDX9MediaSurfacesKHR: D3DQUERYTYPE_EVENT HRESULT = -2005530520 rejected: the D3D9 event query did not complete (count 1)
rusticl: cl_khr_dx9_media_sharing: event query path selected, acquire blocks the CPU until the D3D9 queue drains and release drains the CL queue
rusticl: cl_khr_dx9_media_sharing: CL_CONTEXT_INTEROP_USER_SYNC is CL_TRUE, acquire and release do not sync
rusticl: cl_khr_dx9_media_sharing: clEnqueueAcquireDX9MediaSurfacesKHR: memory object = 2214170670864 count = 1 sync path = event query result = CL_SUCCESS
rusticl: cl_khr_dx9_media_sharing: clEnqueueReleaseDX9MediaSurfacesKHR: memory object = 2214170670864 count = 1 sync path = event query result = CL_SUCCESS
```

- 对象一行的取值是表面或内存对象的指针；`D3DPOOL`、`D3D9 format`、`plane`、`shared handle` 的取值是字段的数值。`D3DFMT_UNKNOWN` 是 0，`A8` 是 28，`L8` 是 50，NV12 是 842094158，YV12 是 842094169。
- `D3DQUERYTYPE_EVENT HRESULT` 一行的取值是 HRESULT 的有符号整数；`D3DERR_DEVICELOST`（`0x88760868`）是 -2005530520。
- 选路的两行与成功入队的两行不带计数：每个进程只写一次选路，每次成功的 acquire 与 release 各写一行。拒绝时不写成功行。
- 同一表面的同一平面已建过对象时写两行，字段名分别是 `surface` 与 `plane`，原因都是 `an OpenCL memory object was already created from this surface plane`。

## 由 D3D9 的媒体表面建对象

```c
cl_mem clCreateFromDX9MediaSurfaceKHR(
    cl_context context,
    cl_mem_flags flags,
    cl_dx9_media_adapter_type_khr adapter_type,
    void *surface_info,
    cl_uint plane,
    cl_int *errcode_ret);
```

| 参数 | 取值 | 说明 |
|---|---|---|
| `flags` | `0`、`CL_MEM_READ_ONLY`、`CL_MEM_WRITE_ONLY`、`CL_MEM_READ_WRITE` | 0 按 `CL_MEM_READ_WRITE`；带主机指针的标志与其它位都不收 |
| `adapter_type` | `CL_ADAPTER_D3D9_KHR`（0x2020）或 `CL_ADAPTER_D3D9EX_KHR`（0x2021） | 要与建上下文时用的适配器属性一致；`CL_ADAPTER_DXVA_KHR` 不支持 |
| `surface_info` | `cl_dx9_surface_info_khr *` | `resource` 是 `IDirect3DSurface9` 指针，`shared_handle` 是 32 位全局共享句柄；两者都不能为空 |
| `plane` | 0 或 1 | NV12 取 0（亮度）、1（色度）；其余格式只取 0 |

表面的 `Pool` 必须是 `D3DPOOL_DEFAULT`，格式只能是下表三种、四行。图像对象的宽高按平面取：NV12 平面 0 是表面的宽 × 高，平面 1 是半宽 × 半高。对象持有 `resource` 的一份 COM 引用（规范要求递增内部媒体表面计数），最后一次放对象时放掉。同一表面的同一平面只能建一个对象，不限于本上下文。判定次序与理由见 [design.md](design.md#判定次序)。

错误码：

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_CONTEXT` | `context` 不是有效的上下文 |
| `CL_INVALID_VALUE` | `flags` 不是上表的取值；`surface_info` 或其 `resource` 为空；`plane` 不是该格式的有效平面 |
| `CL_INVALID_DX9_MEDIA_SURFACE_KHR`（-1011） | 表面不是上下文那台设备建的；`Pool` 不是 `D3DPOOL_DEFAULT`；`shared_handle` 为 `NULL` 或高 32 位不为 0；同一表面的同一平面已建过对象；`GetDesc` 失败 |
| `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` | 格式不在下表，或换成 OpenCL 格式后设备不支持 |
| `CL_INVALID_OPERATION` | 上下文没带 D3D9 适配器、`adapter_type` 与它不同或是 DXVA；上下文里没有支持图像的设备 |
| `CL_OUT_OF_HOST_MEMORY` | 主机侧分配失败 |

错误表依据 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:4814-4843]。

## D3D9 的图像格式

只收下表三种格式（四行）。表取自扩展的 D3D9 / FourCC 格式表、本项目 D3D9 驱动的共享格式对照表与 gallium panfrost 的线性导入表三者的交集 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:3418-3460]：

| D3D9 格式 | 原值 | DXGI 格式 | OpenCL 通道顺序 | OpenCL 通道类型 | 平面 |
|---|---|---|---|---|---|
| `D3DFMT_A8R8G8B8` | 21 | 87 | `CL_BGRA` | `CL_UNORM_INT8` | 0 |
| `D3DFMT_A8B8G8R8` | 32 | 28 | `CL_RGBA` | `CL_UNORM_INT8` | 0 |
| `FOURCC('N','V','1','2')` | 842094158 | 103 | `CL_R` | `CL_UNORM_INT8` | 0（宽 × 高） |
| 同上 | 842094158 | 103 | `CL_RG` | `CL_UNORM_INT8` | 1（半宽 × 半高） |

其余格式一律回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`，日志写 D3D9 格式的数值与原因：

| 原因 | 格式 |
|---|---|
| `the D3D9 format is not in the D3D9 share table of this driver` | `R32F`、`R16F`、`L16`、`L8`、`G32R32F`、`G16R16F`、`G16R16`、`A8L8`、`A32B32G32R32F`、`A16B16G16R16F`、`X8B8G8R8`、`D3DFMT_UNKNOWN` |
| `the DXGI format of this D3D9 format is not in the linear import table of the gallium driver` | `A8`、`X8R8G8B8`、`A16B16G16R16`、`A4R4G4B4` |
| `the D3D9 format is not in the D3D9 image format table of the cl_khr_dx9_media_sharing extension` | `R5G6B5`、`A1R5G5B5`、`A2B10G10R10` |
| `D3DFMT_YV12 is a three-plane format and the D3D9 driver does not share it; only NV12 is imported, YV12 is not` | `FOURCC('Y','V','1','2')` |

## D3D9 的查询

| 查询 | 查询项 | 回什么 | 类型 |
|---|---|---|---|
| `clGetMemObjectInfo` | `CL_MEM_DX9_MEDIA_ADAPTER_TYPE_KHR`（0x2028） | 建对象时给的 `adapter_type` | `cl_dx9_media_adapter_type_khr` |
| `clGetMemObjectInfo` | `CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR`（0x2029） | 建对象时交入的 `cl_dx9_surface_info_khr` 原样（`resource` 与 `shared_handle`） | `cl_dx9_surface_info_khr` |
| `clGetImageInfo` | `CL_IMAGE_DX9_MEDIA_PLANE_KHR`（0x202A） | 建对象时给的平面号 | `cl_uint` |

- 对象不是由 `clCreateFromDX9MediaSurfaceKHR` 建的、或不是图像对象，回 `CL_INVALID_DX9_MEDIA_SURFACE_KHR` 并写一行原因 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6764-6779、6839-6843、4685-4693、4732-4736]。
- 开关没开时这些不是支持的查询项，回 `CL_INVALID_VALUE` 并写一行原因。

## D3D9 的取得与释放

`clEnqueueAcquireDX9MediaSurfacesKHR` 与 `clEnqueueReleaseDX9MediaSurfacesKHR` 的签名与 D3D10 的两个同名入口相同。`num_objects` 为 0 且 `mem_objects` 为 NULL 时什么也不做、回 `CL_SUCCESS`，应用要了事件时照样排一条空命令。

| 情况 | 错误码 |
|---|---|
| `num_objects` 为 0 而 `mem_objects` 不为 NULL，或大于 0 而为 NULL | `CL_INVALID_VALUE` |
| 队列的上下文没带 D3D9 适配器 | `CL_INVALID_CONTEXT` |
| 对象不是按 D3D9 共享表面建的 | `CL_INVALID_MEM_OBJECT` |
| 重复 acquire，或同一个对象在 `mem_objects` 里出现两次 | `CL_DX9_MEDIA_SURFACE_ALREADY_ACQUIRED_KHR`（-1012） |
| 未 acquire 就 release | `CL_DX9_MEDIA_SURFACE_NOT_ACQUIRED_KHR`（-1013） |
| 未 acquire 就把对象交给内核命令 | `CL_DX9_MEDIA_SURFACE_NOT_ACQUIRED_KHR` |

前两行的依据是两个入口的错误表 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7065-7089、7147-7169]；两个专用码的行见 `[SDK: include/CL/cl_dx9_media_sharing.h:85-88]`。

同步按上下文选定的路径做，只有两种，全部调用在应用线程上、入口返回之前完成：

| `sync path` | 什么时候 | 做法 |
|---|---|---|
| `user sync` | 上下文属性 `CL_CONTEXT_INTEROP_USER_SYNC` 为 `CL_TRUE` | 实现不做同步，只记账 |
| `event query` | 其余情况 | acquire 在应用线程上对一个 `D3DQUERYTYPE_EVENT` 查询 `Issue(D3DISSUE_END)`，再轮询 `GetData`（带 `D3DGETDATA_FLUSH`）到 `S_OK`；release 等 CL 队列排空 |

`S_FALSE` 表示未完成，`D3DERR_DEVICELOST` 等按失败返回 `CL_OUT_OF_RESOURCES` 并写原因。第一次 acquire 时选定路径并写一行说明。依据见 `[SDK: shared/d3d9.h 的 IDirect3DQuery9Vtbl、D3DGETDATA_FLUSH]` 与 [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9helper-idirect3dquery9-issue.md]。

## 实现位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/rusticl/rusticl_d3d10.h` | 设备源、设备集、设备对象、LUID、上下文 LUID 比较与上下文属性互斥的判定；资源维度、用途、共享标志、形状、子资源号、全局共享句柄、记账与选路的判定 |
| `src/gallium/frontends/rusticl/rusticl_d3d10.c` | 取适配器 LUID（换算成共用的 D3D11 取法）、持有与放开 COM 引用；资源描述、全局共享句柄、资源所属设备与事件查询 |
| `src/gallium/frontends/rusticl/core/d3d10.rs` | 开关判定、LUID 与上下文属性的错误码和日志行、`D3D10DeviceRef`；资源判定、记账与事件查询的同步状态 |
| `src/gallium/frontends/rusticl/core/d3d_share.rs` | 三种 D3D 互操作共用的登记表、取得状态与查询取值（D3D10 与 D3D9 分支） |
| `src/gallium/frontends/rusticl/core/platform.rs` | `RUSTICL_FEATURES=d3d10` 开关 |
| `src/gallium/frontends/rusticl/core/device.rs` | 报 `cl_khr_d3d10_sharing` |
| `src/gallium/frontends/rusticl/api/platform.rs` | `clGetDeviceIDsFromD3D10KHR` |
| `src/gallium/frontends/rusticl/api/context.rs` | 上下文属性与两项查询；外部内存导入收句柄种类 |
| `src/gallium/frontends/rusticl/api/memory.rs` | 三个建对象入口、两项查询与取得、释放 |
| `src/gallium/frontends/rusticl/api/icd.rs` | 分发表里的六个入口与 `clGetExtensionFunctionAddress` 的同名臂 |
| `src/gallium/frontends/rusticl/mesa/pipe/screen.rs` | `resource_import_win32_handle` 收句柄种类（NT 句柄或全局共享句柄）与平面号 |
| `src/gallium/frontends/rusticl/rusticl_d3d10_test.c` | 判定、COM 取 LUID、资源描述、共享句柄与事件查询的主机单测 |
| `src/gallium/frontends/rusticl/rusticl_dx9.h` | 适配器类型、设备集、适配器对象、LUID、多项选择、上下文 LUID 比较与上下文属性互斥的判定；媒体表面的格式、池、平面、共享句柄、记账与选路的判定 |
| `src/gallium/frontends/rusticl/rusticl_dx9.c` | 取适配器 LUID 的两支、持有与放开 COM 引用；表面描述、表面所属设备与事件查询 |
| `src/gallium/frontends/rusticl/core/dx9.rs` | 开关判定、适配器与上下文属性的错误码和日志行、`D3D9AdapterRef`；媒体表面的判定与事件查询的同步状态 |
| `src/gallium/frontends/rusticl/core/context.rs` | D3D9 适配器的引用、acquire 与 release 的同步状态、导入时的平面号 |
| `src/gallium/frontends/rusticl/core/memory.rs` | 图像导入收平面号，经外部内存通路上到 gallium |
| `src/gallium/frontends/rusticl/core/platform.rs` | `RUSTICL_FEATURES=dx9` 开关 |
| `src/gallium/frontends/rusticl/core/device.rs` | 报 `cl_khr_dx9_media_sharing` |
| `src/gallium/frontends/rusticl/api/platform.rs` | `clGetDeviceIDsFromDX9MediaAdapterKHR` |
| `src/gallium/frontends/rusticl/api/context.rs` | 上下文属性与三项查询 |
| `src/gallium/frontends/rusticl/api/memory.rs` | `clCreateFromDX9MediaSurfaceKHR`、三项查询与取得、释放 |
| `src/gallium/frontends/rusticl/api/icd.rs` | 分发表里的四个 D3D9 入口与 `clGetExtensionFunctionAddress` 的同名臂 |
| `src/gallium/frontends/rusticl/rusticl_dx9_test.c` | 判定、多项选择、COM 取 LUID、表面描述、格式、平面、池、共享句柄、记账与事件查询的主机单测 |
