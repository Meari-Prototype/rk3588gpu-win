# D3D11 互操作的参考

- 文档号：`CMP-FEAT-D3D11`。

本文件写 `cl_khr_d3d11_sharing` 的对外接口、开关、上下文属性与日志行。做法与理由见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 报的扩展

| 扩展 | 版本 | 报的条件 |
|---|---|---|
| `cl_khr_d3d11_sharing` | 1.0.0 | 在 Windows 上（缺省），`RUSTICL_FEATURES=d3d11=0` 关掉 |

缺省报：D3D11 共享的一组判据已在开发板通过。不带共享标志的资源、缓冲与三维纹理也收：带 NT 共享标志的单子资源二维纹理零拷贝，其余在 acquire 与 release 时拷贝，见 [README.md](README.md#开关) 与 [design.md](design.md#拷贝式影子)。

报扩展不按设备挑：同一个平台上每台设备都报，入口也照给。设备没有 LUID 时（例如电脑上的 llvmpipe 档）`clGetDeviceIDsFromD3D11KHR` 在那台设备上回 `CL_DEVICE_NOT_FOUND`。

## 取入口

这组名字是 ICD 加载器按名单拦截的 ICD-aware 扩展函数：经加载器（`OpenCL.dll`）取地址时，得到的是加载器自己的跳板，不是实现的指针。跳板把调用经分发表转回实现，分发表里这六个名字的表项按名字向实现查询（cl_khr_icd2 的 `clIcdGetFunctionAddressForPlatformKHR`）。实现把六个名字都填进表里；直接取地址的那条路（`clGetExtensionFunctionAddress` 与 `clGetExtensionFunctionAddressForPlatform` 对加载器拦截名单之外的名字）仍按开关给指针：

```c
clGetDeviceIDsFromD3D11KHR_fn f = (clGetDeviceIDsFromD3D11KHR_fn)
    clGetExtensionFunctionAddressForPlatform(platform, "clGetDeviceIDsFromD3D11KHR");
```

- 开关没开时取地址回空指针。
- 开关开着时，六个名字都能取到：`clGetDeviceIDsFromD3D11KHR`、`clCreateFromD3D11BufferKHR`、`clCreateFromD3D11Texture2DKHR`、`clCreateFromD3D11Texture3DKHR`、`clEnqueueAcquireD3D11ObjectsKHR`、`clEnqueueReleaseD3D11ObjectsKHR`。
- 开关没开时，经加载器跳板进来的调用由入口自身拒绝并写日志（错误码 `CL_INVALID_OPERATION`，与加载器对空表项的取值相同），见下面"日志行"。

六个入口都已实现，扩展报出来时都给出：应用会按规范的名字去取这六个入口，缺一个就会在取入口那一步失败。

## 接口

| 入口 | 状态 | 作用 |
|---|---|---|
| `clGetDeviceIDsFromD3D11KHR` | 已实现 | 把 D3D11 的设备或 DXGI 适配器对上本平台的 OpenCL 设备 |
| `clCreateFromD3D11BufferKHR` | 已实现，CPU 暂存 | 由 D3D11 的缓冲建缓冲对象，见"缓冲与三维纹理" |
| `clCreateFromD3D11Texture2DKHR` | 已实现 | 由 D3D11 二维纹理的一个子资源建二维图像：零拷贝、GPU 影子或 CPU 暂存 |
| `clCreateFromD3D11Texture3DKHR` | 已实现，CPU 暂存 | 由 D3D11 三维纹理的一个 mip 建三维图像，见"缓冲与三维纹理" |
| `clEnqueueAcquireD3D11ObjectsKHR` | 已实现 | 把对象交给 OpenCL 使用，见"acquire 与 release" |
| `clEnqueueReleaseD3D11ObjectsKHR` | 已实现 | 把对象交回 D3D11 |

### clGetDeviceIDsFromD3D11KHR

```c
cl_int clGetDeviceIDsFromD3D11KHR(
    cl_platform_id platform,
    cl_d3d11_device_source_khr d3d_device_source,
    void *d3d_object,
    cl_d3d11_device_set_khr d3d_device_set,
    cl_uint num_entries,
    cl_device_id *devices,
    cl_uint *num_devices);
```

| 参数 | 取值 | 说明 |
|---|---|---|
| `d3d_device_source` | `CL_D3D11_DEVICE_KHR`（0x4019） | `d3d_object` 是 `ID3D11Device` 指针 |
| | `CL_D3D11_DXGI_ADAPTER_KHR`（0x401A） | `d3d_object` 是 `IDXGIAdapter` 指针 |
| `d3d_device_set` | `CL_PREFERRED_DEVICES_FOR_D3D11_KHR`（0x401B） | 与下一种结果相同 |
| | `CL_ALL_DEVICES_FOR_D3D11_KHR`（0x401C） | 与上一种结果相同 |
| `num_entries` | 1 及以上 | 只写一台设备，多出来的位置不动 |
| `devices` | 可为空 | 空时不写设备表 |
| `num_devices` | 可为空 | 空时不写台数 |

匹配只按适配器 LUID，见 [README.md](README.md#设备匹配)。`num_devices` 回 1，`devices` 里是那一台设备。

错误码：

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_PLATFORM` | `platform` 不是本平台的平台 |
| `CL_INVALID_VALUE` | 设备源或设备集不是上表的取值；`devices` 与 `num_devices` 都为空；`num_entries` 为 0 而 `devices` 非空 |
| `CL_INVALID_D3D11_DEVICE_KHR`（-1006） | `d3d_object` 为空；COM 调用失败；适配器 LUID 全为 0 |
| `CL_DEVICE_NOT_FOUND` | 没有设备的 LUID 与这个适配器相同 |

### clCreateFromD3D11Texture2DKHR

```c
cl_mem clCreateFromD3D11Texture2DKHR(
    cl_context context,
    cl_mem_flags flags,
    ID3D11Texture2D *resource,
    cl_uint subresource,
    cl_int *errcode_ret);
```

接收条件，按表中的顺序检查，缺一条就拒绝：

| 判什么 | 收什么 |
|---|---|
| 上下文带 D3D11 设备 | 上下文按 `CL_CONTEXT_D3D11_DEVICE_KHR` 建，否则回 `CL_INVALID_D3D11_RESOURCE_KHR` |
| 支持图像的设备 | 上下文里至少一台设备支持图像，否则回 `CL_INVALID_OPERATION` |
| 资源指针 | 非空，且是 `ID3D11Resource`；取得到资源描述 |
| 资源维度 | `D3D11_RESOURCE_DIMENSION_TEXTURE2D`（3） |
| 子资源号 | 是这张纹理的有效下标：小于 mip 层数乘 array 层数（子资源号 = mip + array 层 × mip 层数 `[SDK: um/d3d11.h:2217-2218]`）；`MipLevels` 为 0（取完整链）时按实际层数算。图像的宽高是这个子资源的宽高（按 mip 层逐级减半，向下取整，最小为 1） |
| 建资源的设备 | 资源由上下文属性 `CL_CONTEXT_D3D11_DEVICE_KHR` 给的那台 D3D11 设备建（`ID3D11DeviceChild::GetDevice` 回的设备与它是同一个对象） |
| 用法与采样 | `Usage` 不是 `D3D11_USAGE_IMMUTABLE`（`DEFAULT`、`DYNAMIC`、`STAGING` 都收）；采样数为 1。共享标志、mip 与 array 层数、`BindFlags` 都不判 |
| 格式 | 在下面的格式表里 |
| 标志 | 只收读写权限与 `CL_MEM_IMMUTABLE_EXT`。带 `CL_MEM_USE_HOST_PTR`、`CL_MEM_ALLOC_HOST_PTR`、`CL_MEM_COPY_HOST_PTR` 的回 `CL_INVALID_VALUE` |
| 设备支持格式 | 上下文里至少一台设备按所给的读写权限支持格式表换出的 OpenCL 图像格式 |
| 像素大小 | OpenCL 图像格式取得到像素大小（格式表里的格式都取得到，作为最后的处理） |
| 没建过 | 同一张资源的同一个子资源还没有内存对象，不论在哪个上下文。对象销毁后可以再建。这一判在取共享句柄之前；之后的步骤失败时登记随之去掉，不占用这个子资源 |

满足条件的资源按选路建对象（`rusticl_d3d11.h` 的 `rusticl_d3d11_route`）：

- 零拷贝：`MiscFlags` 带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`（0x800），单 mip、单层。本实现从 `ID3D11Resource` 取 `IDXGIResource1`，调 `CreateSharedHandle` 得到 NT 句柄，再按外部内存那条导入路径建对象。宽高取自资源描述，行距与分配大小由打开分配时从建侧的私有数据核对。
- GPU 影子（缺省，设环境变量 `RUSTICL_D3D11_GPU_SHADOW=0` 时关闭并改走 CPU 暂存，说明见 [design.md](design.md#拷贝式影子)）：其余纹理（不带标志、旧式 `MISC_SHARED`、多 mip 或多层）。建一张子资源大小、单 mip、单层、带 `SHARED | SHARED_NTHANDLE` 的影子纹理，按它的 NT 句柄走同一条导入路径；acquire 时拷进影子，release 时拷回。影子建不成或导入失败时退到 CPU 暂存。
- CPU 暂存：CL 对象是普通的二维图像，经 `STAGING` 纹理与主机缓冲在 acquire 与 release 时拷。

拷贝的时机与同步见 [design.md](design.md#拷贝式影子)。

建出的图像对应用报紧排的行距：`clGetImageInfo(CL_IMAGE_ROW_PITCH)` 与 `clEnqueueMapImage` 返回的行距都等于宽乘以像素字节数（`R8G8B8A8_UNORM` 的 60 像素宽纹理为 240）。这个值描述映射给应用的主机缓冲，不是资源在设备上的行距；设备上的行距按 256 字节对齐，映射与取消映射时逐行换算。`CL_IMAGE_SLICE_PITCH` 对二维图像回 0。

`flags` 给 0 时按 `CL_MEM_READ_WRITE`。

错误码：

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_CONTEXT` | `context` 不是有效的上下文 |
| `CL_INVALID_OPERATION` | 上下文里没有支持图像的设备 |
| `CL_INVALID_VALUE` | 子资源号不是这张纹理的有效下标；`flags` 里有主机指针类标志 |
| `CL_INVALID_D3D11_RESOURCE_KHR`（-1007） | 上下文建时没带 `CL_CONTEXT_D3D11_DEVICE_KHR`（检查在资源检查之前，见 [design.md](design.md) 的"上下文与 D3D11 设备的关系"）；`resource` 为空；资源不是二维纹理；资源不是上下文的 D3D11 设备建的；用法是 `D3D11_USAGE_IMMUTABLE`；带多重采样；同一张资源的同一个子资源已有对象；零拷贝的纹理 `CreateSharedHandle` 或打开分配失败 |
| `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` | `DXGI_FORMAT` 不在格式表里；设备不支持这张表给出的 OpenCL 图像格式；图像格式没有像素大小（作为最后的处理：本表里的格式都取得到像素大小，正常走不到） |
| `CL_OUT_OF_RESOURCES` | CPU 暂存的 `STAGING` 纹理建不成（日志写 HRESULT） |
| `CL_OUT_OF_HOST_MEMORY` | 建对象时主机内存不足 |

各码的条件取自规范的错误表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5034-5056]`。子资源号出界与同一子资源建第二次两项，CTS 的 d3d11 用例期望的码与规范相同 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/d3d11/misc.cpp:79-101]`。

### 缓冲与三维纹理

`clCreateFromD3D11BufferKHR` 与 `clCreateFromD3D11Texture3DKHR` 走 CPU 暂存：D3D 一侧只为单 mip、单 array、无多重采样的二维纹理建共享分配，D3D11 也只共享二维纹理，缓冲与三维纹理没有可共享的拷贝目标（见 [design.md](design.md#拷贝式影子)）。CL 对象是普通的 rusticl 缓冲或三维图像，经一份 `STAGING` 资源与一块主机缓冲在 acquire 与 release 时拷。

| 入口 | CL 对象 | 与二维纹理不同的条件 |
|---|---|---|
| `clCreateFromD3D11BufferKHR` | 缓冲，大小是 `ByteWidth` | 资源维度是 `D3D11_RESOURCE_DIMENSION_BUFFER`（1）；没有子资源号与格式；CTS 的缓冲组用 `DEFAULT` 与 `DYNAMIC` 两种用法 |
| `clCreateFromD3D11Texture3DKHR` | 三维图像，大小是 `subresource` 那一 mip 的宽高深 | 资源维度是 `D3D11_RESOURCE_DIMENSION_TEXTURE3D`（4）；子资源号即 mip 层，不小于 mip 层数时回 `CL_INVALID_VALUE`；格式按下面的表换，且要有设备按三维图像支持换出的格式 |

其余的判定与二维纹理相同：上下文无效回 `CL_INVALID_CONTEXT`；上下文建时没带 `CL_CONTEXT_D3D11_DEVICE_KHR` 回 `CL_INVALID_D3D11_RESOURCE_KHR`，这一判在资源检查之前；`flags` 带主机指针类标志（或读写权限给两个以上）回 `CL_INVALID_VALUE`；`resource` 为空、维度与入口不符、资源不是上下文的设备建的、用法是 `IMMUTABLE`、同一资源（三维为同一 mip）已有对象回 `CL_INVALID_D3D11_RESOURCE_KHR`；`STAGING` 建不成回 `CL_OUT_OF_RESOURCES`。各码取自规范的错误表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1955-1966、5099-5120]`。

### 图像格式

DXGI 格式换 OpenCL 图像格式按这张表。表外的格式回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`，日志写 `DXGI_FORMAT` 的数值。表的来源与取舍见 [design.md](design.md) 的"已知限制"。

| `DXGI_FORMAT`（值） | `image_channel_order` | `image_channel_data_type`（按 `DXGI_FORMAT` 的顺序） |
|---|---|---|
| `R32G32B32A32_FLOAT`（2）、`_UINT`（3）、`_SINT`（4） | `CL_RGBA` | `CL_FLOAT`、`CL_UNSIGNED_INT32`、`CL_SIGNED_INT32` |
| `R16G16B16A16_FLOAT`（10）、`_UNORM`（11）、`_UINT`（12）、`_SNORM`（13）、`_SINT`（14） | `CL_RGBA` | `CL_HALF_FLOAT`、`CL_UNORM_INT16`、`CL_UNSIGNED_INT16`、`CL_SNORM_INT16`、`CL_SIGNED_INT16` |
| `B8G8R8A8_UNORM`（87） | `CL_BGRA` | `CL_UNORM_INT8` |
| `R8G8B8A8_UNORM`（28）、`_UINT`（30）、`_SNORM`（31）、`_SINT`（32） | `CL_RGBA` | `CL_UNORM_INT8`、`CL_UNSIGNED_INT8`、`CL_SNORM_INT8`、`CL_SIGNED_INT8` |
| `R32G32_FLOAT`（16）、`_UINT`（17）、`_SINT`（18） | `CL_RG` | `CL_FLOAT`、`CL_UNSIGNED_INT32`、`CL_SIGNED_INT32` |
| `R16G16_FLOAT`（34）、`_UNORM`（35）、`_UINT`（36）、`_SNORM`（37）、`_SINT`（38） | `CL_RG` | `CL_HALF_FLOAT`、`CL_UNORM_INT16`、`CL_UNSIGNED_INT16`、`CL_SNORM_INT16`、`CL_SIGNED_INT16` |
| `R8G8_UNORM`（49）、`_UINT`（50）、`_SNORM`（51）、`_SINT`（52） | `CL_RG` | `CL_UNORM_INT8`、`CL_UNSIGNED_INT8`、`CL_SNORM_INT8`、`CL_SIGNED_INT8` |
| `R32_FLOAT`（41）、`_UINT`（42）、`_SINT`（43） | `CL_R` | `CL_FLOAT`、`CL_UNSIGNED_INT32`、`CL_SIGNED_INT32` |
| `R16_FLOAT`（54）、`_UNORM`（56）、`_UINT`（57）、`_SNORM`（58）、`_SINT`（59） | `CL_R` | `CL_HALF_FLOAT`、`CL_UNORM_INT16`、`CL_UNSIGNED_INT16`、`CL_SNORM_INT16`、`CL_SIGNED_INT16` |
| `R8_UNORM`（61）、`_UINT`（62）、`_SNORM`（63）、`_SINT`（64） | `CL_R` | `CL_UNORM_INT8`、`CL_UNSIGNED_INT8`、`CL_SNORM_INT8`、`CL_SIGNED_INT8` |
| `B8G8R8A8_UNORM_SRGB`（91） | `CL_sBGRA` | `CL_UNORM_INT8` |
| `R8G8B8A8_UNORM_SRGB`（29） | `CL_sRGBA` | `CL_UNORM_INT8` |
| `R10G10B10A2_UNORM`（24） | `CL_ABGR` | `CL_UNORM_INT_2_101010_EXT` |
| `B5G6R5_UNORM`（85） | `CL_RGB` | `CL_UNORM_SHORT_565` |

前 10 行（37 种格式）照规范的"DXGI 格式与 OpenCL 图像格式对照表" `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:3483-3535]`，后 4 行是规范表外、原有的线性导入格式（取自 Vulkan 驱动的导入表 `src/panfrost/vulkan/panvk_ext_mem_win32.h`），按共享标志建的这几种资源照旧可用。

每一行换出的 OpenCL 格式，在 rusticl 里对应的 gallium 格式与 D3D 用户态驱动给这个 DXGI 格式建资源时用的 gallium 格式相同，导入后两侧按同一位序解释：

- `R10G10B10A2_UNORM`：建侧是 `PIPE_FORMAT_R10G10B10A2_UNORM`（R 在最低 10 位，A 在最高 2 位）。rusticl 里对应它的只有 `CL_ABGR` + `CL_UNORM_INT_2_101010_EXT`（扩展 `cl_ext_image_unorm_int_2_101010`）。`CL_RGBA` + `CL_UNORM_INT_101010_2` 对应 `PIPE_FORMAT_A2B10G10R10_UNORM`，A 在最低 2 位，位序相反，不能用 `[参考: src/gallium/frontends/rusticl/core/format.rs 的格式表；src/gallium/frontends/d3d10umd/Format.cpp 的 DXGI_FORMAT_R10G10B10A2_UNORM 一项]`。
- `B5G5R5A1_UNORM` 不在表里：`CL_UNORM_SHORT_555` 只能配 `CL_RGB` 或 `CL_RGBx`（没有 alpha 位），配 `CL_BGRA` 时 rusticl 的 `validate_image_format` 回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`，OpenCL 没有 5:5:5:1 带 alpha 的格式。`CL_UNORM_SHORT_565`、`CL_UNORM_INT_101010` 同样只配这两种通道顺序。本机没有 OpenCL 规范的格式描述表原文，这条搭配规则取自 rusticl 的 `validate_image_format`（`api/memory.rs`），CTS 的像素大小函数对这三种类型在通道数不是 3 时回 0 也与之一致 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/vulkan_wrapper/opencl_vulkan_wrapper.cpp:402-424]`。

这张表给出的 OpenCL 格式还要设备报得出来才算收到：本实现按设备报的格式表逐项查询，查询不到时返回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 并写一行日志。`B5G6R5_UNORM` 一行的搭配合法，但 rusticl 的格式表没有启用 `CL_RGB` + `CL_UNORM_SHORT_565`，设备报不出来，这一行的资源一律被拒。`R10G10B10A2_UNORM` 一行要设备报 `cl_ext_image_unorm_int_2_101010`。

### 内存对象与图像的查询

| 查询 | 回什么 | 类型 |
|---|---|---|
| `clGetMemObjectInfo(CL_MEM_D3D11_RESOURCE_KHR)`（0x401E） | 建这个对象时给的 `ID3D11Resource` 指针；对象不是由 `clCreateFromD3D11*` 建的回 `CL_INVALID_D3D11_RESOURCE_KHR` | `void *` |
| `clGetMemObjectInfo(CL_MEM_PROPERTIES)` | 空，`param_value_size_ret` 为 0：入口不收属性表，与其它不带属性表的建对象入口相同。导入时内部用的句柄属性表不返回给应用 | `cl_mem_properties[]` |
| `clGetImageInfo(CL_IMAGE_D3D11_SUBRESOURCE_KHR)`（0x401F） | 建这个对象时给的子资源号；对象不是由 `clCreateFromD3D11Texture2DKHR` 或 `clCreateFromD3D11Texture3DKHR` 建的回 `CL_INVALID_D3D11_RESOURCE_KHR` | `cl_uint` |

两项的错误码取自规范 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6852-6856、4744-4747]`。规范的这两条以"扩展报出"为前提：开关没开时两项不是支持的查询项，回 `CL_INVALID_VALUE`。两种拒绝都写一行原因，字段名是查询项名，取值是对象指针。

指针取自对象构造时取的一份 COM 引用，对象销毁时放掉：规范要求建对象时增加资源的内部引用计数，OpenCL 对象的引用计数归零时减回来 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5020-5024]`。`CL_MEM_D3D11_RESOURCE_KHR` 返回的指针因此在 OpenCL 对象生命期内保持有效；应用经 D3D11 接口删掉资源之后再使用对应的 OpenCL 对象，行为未定义 `[参考: ext-src\opencl-docs\api\opencl_architecture.asciidoc:994-999]`。

### acquire 与 release

```c
cl_int clEnqueueAcquireD3D11ObjectsKHR(
    cl_command_queue command_queue,
    cl_uint num_objects,
    const cl_mem *mem_objects,
    cl_uint num_events_in_wait_list,
    const cl_event *event_wait_list,
    cl_event *event);

cl_int clEnqueueReleaseD3D11ObjectsKHR(/* 参数同上 */);
```

两个入口各在队列里排一个命令。acquire 把对象交给 OpenCL 使用，release 交回 D3D11。同一个对象要轮着来：acquire 之后才能在内核里用，release 之后才能再 acquire。设参数不受这条限制：`clSetKernelArg` 只绑定对象，判点在命令入队（`clEnqueueNDRangeKernel`、`clEnqueueTask`）。

拒绝的情况与错误码：

| 情况 | 错误码 |
|---|---|
| `num_objects` 为 0 且 `mem_objects` 为 NULL | `CL_SUCCESS`：不同步、不改任何对象的状态；只排一条空命令，等事件表里的事件做完后完成，应用要了事件时给出它 |
| `num_objects` 为 0 而 `mem_objects` 不为 NULL，或大于 0 而为 NULL | `CL_INVALID_VALUE` |
| `mem_objects` 里有一项不是内存对象 | `CL_INVALID_MEM_OBJECT` |
| 队列的上下文建时没带 `CL_CONTEXT_D3D11_DEVICE_KHR` | `CL_INVALID_CONTEXT`（先于下面各行判） |
| 对象不在命令队列所在的上下文 | `CL_INVALID_CONTEXT`（规范的错误表没有这一条，照对象与队列上下文不符时的通常做法） |
| 对象不是按 D3D11 资源建的 | `CL_INVALID_MEM_OBJECT` |
| 重复 acquire，或者同一个对象在 `mem_objects` 里出现两次（acquire 时） | `CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR` |
| 未 acquire 就 release，或者同一个对象在 `mem_objects` 里出现两次（release 时） | `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` |
| 未 acquire 就把对象交给内核命令（`clEnqueueNDRangeKernel`、`clEnqueueTask`） | `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` |

除注明的一行外，各行取自两个入口的错误表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7409-7427、7491-7510]`。最后一行见 [design.md](design.md) 的"同步的实现"。

同步：`CL_CONTEXT_INTEROP_USER_SYNC` 为真时实现不动，全部由应用排。为假时实现用共享栅栏：每个上下文一个 acquire 栅栏，上下文里每台 CL 设备第一次 acquire 时各导入一份，队列等自己设备上的那份；每个 release 过的 CL 队列一个 release 栅栏（该队列第一次 release 时建并在该队列的设备上导入，一个上下文最多 64 个，已销毁且点都已到的队列的栅栏由同一台设备上的新队列接手）。取不到 5 代设备或 4 代上下文时退回事件查询；某台设备导入不了 acquire 栅栏时，这台设备上的 acquire 由队列工作线程在 CPU 上等 acquire 栅栏到点（应用线程不阻塞）；某个队列取不到 release 栅栏时只这次 release 在 CPU 上等 CL 做完。上下文销毁时毁 release 栅栏，等各栅栏最后一个点共用总时限 5 秒。同一上下文的几个队列各自 release 时互不等待。两条路的做法与代价见 [design.md](design.md#acquire%20与%20release%20的同步)，选路与退回的日志行见下面"日志行"一节。拷贝式对象（GPU 影子与 CPU 暂存）的拷贝插在三条路里（用户同步也插），见 [design.md](design.md#拷贝式影子)；拷贝失败时入口回 `CL_OUT_OF_RESOURCES`。

## 上下文属性

| 属性 | 取值 | 说明 |
|---|---|---|
| `CL_CONTEXT_D3D11_DEVICE_KHR`（0x401D） | `ID3D11Device` 指针 | 可选，缺省值 NULL。非 NULL 时本实现取一次 COM 引用，上下文销毁时放掉 |

`clCreateContext`（与 `clCreateContextFromType`）对这一项的判定：

| 情况 | 结果 |
|---|---|
| 开关没开 | `CL_INVALID_PROPERTY`，写一行原因 |
| 属性值为 NULL | 等于没指定 D3D11 设备，上下文仍然正常建立 |
| D3D11 设备的适配器 LUID 与某台 OpenCL 设备的 `CL_DEVICE_LUID_KHR` 不同，或 OpenCL 设备不报 LUID | `CL_INVALID_D3D11_DEVICE_KHR`，写一行原因（取值是 D3D11 设备的 LUID） |
| 同时带非空的 `CL_GL_CONTEXT_KHR` | `CL_INVALID_OPERATION`，写一行原因 |

依据 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3304-3310、3484-3495]`。判法与不报 LUID 的设备（x64 档的 llvmpipe）的后果见 [design.md](design.md) 的"上下文与 D3D11 设备的关系"。

建对象、取得与释放都要求上下文带它建：没带时建对象回 `CL_INVALID_D3D11_RESOURCE_KHR`，取得与释放回 `CL_INVALID_CONTEXT`，见各入口的错误码表。

## 上下文查询

| 查询项 | 回什么 | 类型 |
|---|---|---|
| `CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR`（0x402D） | `CL_TRUE` | `cl_bool` |

`CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR` 恒为 `CL_TRUE`，按规范原意：带共享标志的资源与 OpenCL 共享时比不带的快 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3921-3929]`。本实现里带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 的单子资源二维纹理零拷贝，其余在 acquire 与 release 时拷贝。这一项只在开关打开（扩展报出）时认；开关没开时与不认识的查询项一样回 `CL_INVALID_VALUE`，日志写 `clGetContextInfo: param_name = <查询项的值> rejected`。

`CL_CONTEXT_D3D11_DEVICE_KHR` 不是查询项，`clGetContextInfo` 回 `CL_INVALID_VALUE` 并写一行原因。扩展规范只把它列为 `clCreateContext` 的属性名 `[参考: ext-src\opencl-docs\api\cl_khr_d3d11_sharing.asciidoc:39-42]`，`clGetContextInfo` 的查询项表里没有它 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3870-3932、3943]`。`cl_d3d11.h` 把它列在 `cl_context_info` 之下 `[SDK: include/CL/cl_d3d11.h:88-90]`，那是头文件的分组（规范仓库的 `xml/cl.xml` 同样这样分组）。应用读回建上下文时给的设备用 `CL_CONTEXT_PROPERTIES`，CTS 的 d3d11 用例也这样读 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/d3d11/main.cpp:387-418]`。

## 设备查询

| 查询项 | 值 |
|---|---|
| `CL_DEVICE_LUID_KHR` | 打开适配器时用的那个 LUID，8 字节 |
| `CL_DEVICE_LUID_VALID_KHR` | 有 LUID 时为 `CL_TRUE` |

`clGetDeviceIDsFromD3D11KHR` 比的就是这两个查询报出来的 8 字节。

## 日志行

拒绝时向 stderr 写一行，内容是对象名、字段名、取值与原因。同一个原因只在第一次与每第 1000 次写，之后只计数：

```
rusticl: clGetDeviceIDsFromD3D11KHR: d3d_device_source = 12345 rejected: device source is neither CL_D3D11_DEVICE_KHR nor CL_D3D11_DXGI_ADAPTER_KHR (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: d3d_object = 0 rejected: D3D11 device object is NULL (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: d3d_device_set = 0 rejected: device set is neither CL_PREFERRED_DEVICES_FOR_D3D11_KHR nor CL_ALL_DEVICES_FOR_D3D11_KHR (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: adapter LUID = 16409 rejected: ID3D11Device::QueryInterface(IDXGIDevice) failed (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: adapter LUID = 16409 rejected: adapter LUID is all zero (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: adapter LUID = 189498252066816 rejected: no device on this platform reports this adapter LUID (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: devices = 0 rejected: devices and num_devices are both NULL (count 1)
rusticl: clGetDeviceIDsFromD3D11KHR: num_entries = 0 rejected: num_entries is 0 while devices is not NULL (count 1)
rusticl: clGetContextInfo: param_name = 16429 rejected: cl_khr_d3d11_sharing is not enabled (RUSTICL_FEATURES does not contain d3d11) (count 1)
rusticl: clGetContextInfo: param_name = 16413 rejected: CL_CONTEXT_D3D11_DEVICE_KHR is a clCreateContext property, not a clGetContextInfo query; read CL_CONTEXT_PROPERTIES (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: flags = 8 rejected: flags are not valid for a memory object created from a D3D11 resource (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D11_DEVICE_KHR = 2214170670864 rejected: cl_khr_d3d11_sharing is not enabled, set RUSTICL_FEATURES=d3d11 (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D11_DEVICE_KHR adapter LUID = 78700 rejected: the OpenCL device reports no adapter LUID, so it cannot share resources with any D3D11 device (count 1)
rusticl: clCreateContext: CL_CONTEXT_D3D11_DEVICE_KHR adapter LUID = 83620 rejected: the D3D11 device is on another adapter than the OpenCL device (adapter LUIDs differ) (count 1)
rusticl: clCreateContext: CL_GL_CONTEXT_KHR = 1 rejected: D3D11 interoperability (CL_CONTEXT_D3D11_DEVICE_KHR) and OpenGL interoperability are both specified (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: CL_CONTEXT_D3D11_DEVICE_KHR = 0 rejected: the context was not created with a D3D11 device, so the resource is not from its D3D11 device (count 1)
rusticl: clCreateFromD3D11BufferKHR: CL_CONTEXT_D3D11_DEVICE_KHR = 0 rejected: the context was not created with a D3D11 device, so the resource is not from its D3D11 device (count 1)
rusticl: clCreateFromD3D11Texture3DKHR: CL_CONTEXT_D3D11_DEVICE_KHR = 0 rejected: the context was not created with a D3D11 device, so the resource is not from its D3D11 device (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: CL_CONTEXT_D3D11_DEVICE_KHR = 0 rejected: the context of the command queue was not created with a D3D11 device (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: num_objects = 0 rejected: number of memory objects is zero while the object list is not NULL (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: num_objects = 1 rejected: object list is NULL while the number of memory objects is not zero (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: memory object = 2214170670864 rejected: memory object was not created from a D3D11 resource (count 1)
rusticl: clGetMemObjectInfo: CL_MEM_D3D11_RESOURCE_KHR = 2214170670864 rejected: memory object was not created from a D3D11 resource (count 1)
rusticl: clGetImageInfo: CL_IMAGE_D3D11_SUBRESOURCE_KHR = 2214170670864 rejected: memory object was not created from a D3D11 resource (count 1)
rusticl: clGetMemObjectInfo: CL_MEM_D3D11_RESOURCE_KHR = 2214170670864 rejected: cl_khr_d3d11_sharing is not enabled (RUSTICL_FEATURES does not contain d3d11) (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: resource dimension = 1 rejected: resource is a D3D11 buffer, which only clCreateFromD3D11BufferKHR takes (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: resource dimension = 4 rejected: resource is a D3D11 3D texture, which only clCreateFromD3D11Texture3DKHR takes (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: usage = 1 rejected: resource was created with D3D11_USAGE_IMMUTABLE (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: sample_count = 4 rejected: texture is multisampled (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: subresource = 16 rejected: subresource is not a valid subresource index of the resource (mip levels x array layers) (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: d3d11_resource = 2214170670864 rejected: the resource was created by another D3D11 device than CL_CONTEXT_D3D11_DEVICE_KHR of the context (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: d3d11_resource = 2214170670864 rejected: an OpenCL memory object was already created from this subresource (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: subresource = 0 rejected: an OpenCL memory object was already created from this subresource (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: DXGI format = 88 rejected: DXGI format is not in the DXGI to OpenCL image format table (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: OpenCL image format = 4274 rejected: no device in the context supports the OpenCL image format of this DXGI format (count 1)
rusticl: clCreateFromD3D11Texture2DKHR: CreateSharedHandle HRESULT = 2147942487 rejected: IDXGIResource1::CreateSharedHandle failed (count 1)
rusticl: clCreateFromD3D11BufferKHR: resource dimension = 3 rejected: resource is a D3D11 2D texture, which only clCreateFromD3D11Texture2DKHR takes (count 1)
rusticl: clCreateFromD3D11Texture3DKHR: subresource = 4 rejected: subresource is not a valid subresource index of the resource (mip levels x array layers) (count 1)
rusticl: clCreateFromD3D11BufferKHR: STAGING copy HRESULT = 2147942414 rejected: ID3D11Device refused the STAGING resource for the CPU copy (count 1)
```

`resource dimension` 一行的取值是原值：`D3D11_RESOURCE_DIMENSION_BUFFER` 是 1、`_TEXTURE2D` 是 3、`_TEXTURE3D` 是 4，原因写资源是哪一类、该交给哪个入口。`usage` 一行的取值是 `D3D11_USAGE` 的原值，`IMMUTABLE` 是 1。`STAGING copy HRESULT` 一行是 CPU 暂存建不成 `STAGING`，入口回 `CL_OUT_OF_RESOURCES`，取值是 `HRESULT` 的原值按无符号整数写（例中 `E_OUTOFMEMORY`）。

三个建对象入口与取得、释放各有一行"上下文没带设备"的拒绝：字段名是 `CL_CONTEXT_D3D11_DEVICE_KHR`，取值 0。建对象侧这一行先于资源维度那一行；取得与释放的那一行先于对象检查，与 `CL_CONTEXT_INTEROP_USER_SYNC` 无关。

`clCreateContext` 的 `adapter LUID` 一行取值是 D3D11 设备的适配器 LUID 的 8 字节按小端有符号整数，与 `clGetDeviceIDsFromD3D11KHR` 的同名行同一写法；`OpenCL image format` 一行取值是 `image_channel_order`（`CL_RGB` 是 0x10B2，即 4274）。

内核命令入队的拒绝行与 acquire、release 的成功行：

```
rusticl: clEnqueueNDRangeKernel: memory object = 2214170670864 rejected: memory object is used by a kernel while it is not acquired (count 1)
rusticl: cl_khr_d3d11_sharing: clEnqueueAcquireD3D11ObjectsKHR: memory object = 2214170670864 count = 1 sync path = shared fence result = CL_SUCCESS
rusticl: cl_khr_d3d11_sharing: clEnqueueReleaseD3D11ObjectsKHR: memory object = 2214170670864 count = 1 sync path = shared fence result = CL_SUCCESS
```

- 第一行是内核命令入队时参数里有未 acquire 的对象，错误码 `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR`。`memory object` 一栏是对象指针按无符号整数。`clEnqueueTask` 走同一个检查，对象名写 `clEnqueueNDRangeKernel`。
- 后两行在 acquire 与 release 成功入队后各写一行。`memory object` 是第一个对象的指针，`count` 是对象个数，`sync path` 是 `user sync`、`shared fence`、`event query` 之一，`result` 恒为 `CL_SUCCESS`。拒绝时不写这两行，拒绝日志已带原因。release 的这一行在拷贝回与（事件查询路的）D3D11 排空之后写。

`flags` 那一行三个建对象入口都会写（对象名换成各自的入口名），取值是 `flags` 的原值，例如 `CL_MEM_USE_HOST_PTR` 是 8；导入的对象不收主机指针类标志，读写权限也至多给一个。`clGetContextInfo` 的 `param_name` 一行取值是查询项的原值：`CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR` 是 0x402D，即 16429，`CL_CONTEXT_D3D11_DEVICE_KHR` 是 0x401D，即 16413。两项查询 `CL_MEM_D3D11_RESOURCE_KHR`、`CL_IMAGE_D3D11_SUBRESOURCE_KHR` 的拒绝行字段名是查询项名，取值是对象指针。

`CreateSharedHandle HRESULT` 那一行的取值是 `HRESULT` 的原值，按有符号整数写，例如 `E_INVALIDARG`（`0x80070057`）是 `2147942487`。这一行只在零拷贝那条路上出现：走这条路的纹理带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`。

`usage` 与 `sample_count` 两行是规范允许拒绝的两条：`D3D11_USAGE_IMMUTABLE` 的资源与多重采样的二维纹理。共享标志、mip 层数与 array 层数不是拒绝的理由，只决定走哪条路，见下面的"选路日志"。

`adapter LUID` 那三行里，取 LUID 失败的前两行取值一栏是设备源，不是 LUID：`CL_D3D11_DEVICE_KHR` 是 `0x4019`，即 16409；源是 `CL_D3D11_DXGI_ADAPTER_KHR` 时是 16410。失败发生在取 LUID 的那一步，字段名仍写 `adapter LUID`，原因文字说明是哪一步没过。按 LUID 匹配不到设备的那一行取值一栏是这个 LUID 的 8 字节按有符号整数：板上适配器的 `00000000:0000ac59` 写成 189498252066816。

两行开关（只有显式写了这一项时才写；不设时不写，扩展照报）：

```
rusticl: RUSTICL_FEATURES=d3d11: the sharing extension is reported, resources other than single subresource 2D textures with D3D11_RESOURCE_MISC_SHARED_NTHANDLE are copied at acquire and release
rusticl: RUSTICL_FEATURES=d3d11=0: the sharing extension is turned off
```

六个入口自身的开关拒绝（扩展没报、调用经加载器跳板进来时写；缺省报，只有设了 `RUSTICL_FEATURES=d3d11=0` 才会走到这一行）：

```
rusticl: clCreateFromD3D11Texture2DKHR: RUSTICL_FEATURES = 0 rejected: cl_khr_d3d11_sharing is not enabled (RUSTICL_FEATURES=d3d11=0 turns it off) (count 1)
```

同步与选路的日志行，每个上下文各写一次：

```
rusticl: cl_khr_d3d11_sharing: shared fence path selected, acquire and release sync on the GPU
rusticl: cl_khr_d3d11_sharing: event query path selected, acquire blocks the CPU until the D3D11 queue drains and release drains the CL queue
rusticl: cl_khr_d3d11_sharing: CL_CONTEXT_INTEROP_USER_SYNC is CL_TRUE, acquire and release do not sync
rusticl: clEnqueueAcquireD3D11ObjectsKHR: ID3D11Device::QueryInterface(ID3D11Device5) failed (hresult=0x80004002), falling back to the D3D11 event query path
```

- 第 1 行说明这一次走共享栅栏，第 2 行说明退回事件查询。第 3 行是应用自己同步：实现既不建栅栏，也不排顺序。
- 第 4 行的原因文字有五种：`ID3D11Device::GetImmediateContext returned NULL`、`ID3D11DeviceContext::QueryInterface(ID3D11DeviceContext4) failed`、`ID3D11Device::QueryInterface(ID3D11Device5) failed`、`ID3D11Device5::CreateFence(D3D11_FENCE_FLAG_SHARED) failed`、`ID3D11Fence::CreateSharedHandle failed`。`hresult` 一栏是那一次调用的返回值。

某台 CL 设备导入不了 acquire 栅栏时，这台设备上的 acquire 照样由 D3D11 `Signal`，由队列工作线程在 CPU 上等 acquire 栅栏到这一点，按拒绝行的格式写原因（同一原因只写第一次，之后计数）：

```
rusticl: clEnqueueAcquireD3D11ObjectsKHR: D3D11 interop acquire fence HRESULT = 2147942414 rejected: ID3D11Fence::CreateSharedHandle failed for the acquire fence, on this device the queue thread waits on the CPU for the D3D11 acquire fence point (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: D3D11 interop acquire fence handle = 2252792184160 rejected: CL import of the D3D11 shared acquire fence failed on the queue's device, on this device the queue thread waits on the CPU for the D3D11 acquire fence point (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: D3D11 interop acquire fence of the queue's device = 0 rejected: the acquire fence could not be imported on this device earlier, the queue thread waits on the CPU for the D3D11 acquire fence point (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: D3D11 interop acquire fence CPU wait HRESULT = 2147942406 rejected: WaitForSingleObject on the D3D11 fence completion event failed, the acquire command fails (count 1)
```

- 第 1 行是为这台设备另取 acquire 栅栏的 NT 句柄失败，取值是 `HRESULT` 的原值按无符号整数写。
- 第 2 行是这台设备的 CL 一侧导入失败，取值是 NT 句柄。
- 第 1、2 行每台设备最多出现一次：失败后这台设备不再重试。此后这台设备上的每次 acquire 按第 3 行计数。
- 第 4 行是队列工作线程在 CPU 上等 acquire 栅栏失败，这条 acquire 命令的事件状态记为失败。原因文字取 `CreateEventW failed for the D3D11 fence CPU wait`、`ID3D11Fence::SetEventOnCompletion failed`、`WaitForSingleObject on the D3D11 fence completion event failed` 之一，取值是 `HRESULT` 的原值按无符号整数写（Win32 错误按 `HRESULT_FROM_WIN32` 换算，例中 `ERROR_INVALID_HANDLE`，即 `0x80070006`）。

某个队列取不到 release 栅栏时，这次 release 在 CPU 上等 CL 做完，按拒绝行的格式写原因（同一原因只写第一次，之后计数）：

```
rusticl: clEnqueueReleaseD3D11ObjectsKHR: D3D11 interop release fence HRESULT = 2147942414 rejected: ID3D11Device5::CreateFence(D3D11_FENCE_FLAG_SHARED) failed, this release waits on the CPU (count 1)
rusticl: clEnqueueReleaseD3D11ObjectsKHR: D3D11 interop release fence handle = 2252792184160 rejected: CL import of the D3D11 shared release fence failed, this release waits on the CPU (count 1)
rusticl: clEnqueueReleaseD3D11ObjectsKHR: D3D11 interop release fences in the context = 64 rejected: every release fence of the context belongs to a live queue or has pending points, this release waits on the CPU (count 1)
rusticl: D3D11 interop release fence: destroy timeout ms = 5000 rejected: the last release point was not reached before the fence was destroyed, the D3D11 fence reference is released anyway (count 1)
```

- 第 1 行是建栅栏或取句柄失败，原因文字取 `ID3D11Device5::CreateFence(D3D11_FENCE_FLAG_SHARED) failed` 与 `ID3D11Fence::CreateSharedHandle failed` 之一，取值是 `HRESULT` 的原值按无符号整数写（例中 `E_OUTOFMEMORY`，即 `0x8007000E`）。
- 第 2 行是 CL 一侧导入失败，取值是 NT 句柄。
- 第 3 行是一个上下文的 64 个 release 栅栏都归活着的队列、或都还有未到的点。
- 第 4 行是毁 release 栅栏时到时限仍没等到最后一个点，照样放引用。取值是这个栅栏可用的时限：上下文销毁时各栅栏共用总时限 5 秒，排在后面的栅栏只剩前面用剩的时间（可以是 0）；栅栏在上下文销毁之后才放掉最后一份引用时是 5000。

### 选路日志

建对象成功时写一行选路。同一个入口、同一条路、同一个理由只在第一次与每 1000 次写，带计数：

```
rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = zero copy: single subresource 2D texture with D3D11_RESOURCE_MISC_SHARED_NTHANDLE is opened by its NT handle (count 1)
rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = gpu shadow: resource has no D3D11_RESOURCE_MISC_SHARED_NTHANDLE, the subresource is copied into a shared shadow texture (RUSTICL_D3D11_GPU_SHADOW=0 uses CPU staging instead) (count 1)
rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = gpu shadow: texture has more than one mip level or array layer, the subresource is copied into a shared shadow texture (RUSTICL_D3D11_GPU_SHADOW=0 uses CPU staging instead) (count 1)
rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = cpu staging: resource has no D3D11_RESOURCE_MISC_SHARED_NTHANDLE, the subresource is copied through a STAGING resource on the CPU (RUSTICL_D3D11_GPU_SHADOW=0) (count 1)
rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11BufferKHR: route = cpu staging: D3D11 shares only 2D textures, buffers and 3D textures are copied through a STAGING resource on the CPU (count 1)
rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = cpu staging: falling back from the gpu shadow: ID3D11Device::CreateTexture2D refused the shared shadow texture (D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE) (hresult=0x80070057), DXGI format 16 (count 1)
```

- 路名是 `zero copy`、`gpu shadow`、`cpu staging` 之一，理由与 `rusticl_d3d11_route_reason` 的文字相同。第 2、3 行是缺省（GPU 影子打开）时零拷贝打不开的二维纹理，第 4 行是 `RUSTICL_D3D11_GPU_SHADOW=0` 时的同一种纹理。
- 最后一行是 GPU 影子建不成、退到 CPU 暂存。理由带 DXGI 格式，每种格式各写一次，上板按它核对哪些格式退到了 CPU 暂存。另一种退回原因是影子的 CL 导入失败：`falling back from the gpu shadow: CL import of the shadow texture failed with <错误码>, DXGI format <值>`。

acquire 与 release 时拷贝失败，入口回 `CL_OUT_OF_RESOURCES`，按拒绝行的格式写原因；release 命令没执行（等待表里的事件失败）时 CPU 暂存的对象不拷回，另写一行：

```
rusticl: clEnqueueAcquireD3D11ObjectsKHR: D3D11 copy-in HRESULT = 2147942487 rejected: ID3D11DeviceContext::Map(D3D11_MAP_READ) failed on the STAGING copy (count 1)
rusticl: clEnqueueReleaseD3D11ObjectsKHR: D3D11 copy-out HRESULT = 2147942487 rejected: ID3D11DeviceContext::Map(D3D11_MAP_WRITE) failed on the STAGING copy (count 1)
rusticl: clEnqueueReleaseD3D11ObjectsKHR: memory object = 2214170670864 rejected: the release command did not read the CL object back, the D3D11 resource keeps its content (count 1)
rusticl: clEnqueueAcquireD3D11ObjectsKHR: CL_CONTEXT_D3D11_DEVICE_KHR = 0 rejected: ID3D11Device::GetImmediateContext returned NULL, objects copied at acquire and release fail on this context (count 1)
```

- 最后一行只在 `CL_CONTEXT_INTEROP_USER_SYNC` 为真的上下文上出现：这条路原来不建同步状态，现在为拷贝建一份只有立即上下文的状态，建不成时这个上下文上的拷贝式对象在 acquire 与 release 时失败，零拷贝的对象不受影响。

等待表里有应用在本入口返回之后才置位的用户事件时，入口不等等待表，按拒绝行的格式写一行说明（同一原因只写第一次，之后计数）：

```
rusticl: clEnqueueReleaseD3D11ObjectsKHR: event wait list = 1 rejected: the wait list has a user event the application can only signal after this call returns, the entry does not wait for it: the copy back is ordered after the work submitted to the queue before this call (count 1)
```

- 取值是等待表里用户事件的项数。这条不是错误：拷贝回已经排好并做完，`result = CL_SUCCESS` 那行照写；写这一行是为了在板上分清"这次 D3D11 一侧排在此前提交的工作之后、不在等待表的事件之后"，不是实现丢了等待（判据见 `rusticl_d3d_wait.h`）。

## 单测

判定与 LUID 的字节序有主机单测 `rusticl_d3d11`，源文件 `rusticl_d3d11_test.c`。它只包含判定头 `rusticl_d3d11.h` 与 CL 的两个头，不建 D3D11 设备、不访问 COM，因此不链驱动。meson 只在 Windows 的 x86_64 主机上注册它，注册方式与外部内存的 `rusticl_ext_mem_win32` 相同：ARM64 的产物不能在本机执行，别的平台上没有 `d3d11.h`。

用例：`cl_d3d11.h` 的设备源、设备集与两个上下文键逐个对照本头的副本；表外的取值（`0`、`0x4018`、`0x401B`、`0xFFFFFFFF` 等）；空与非空设备对象；LUID 全 0、板上真实的 `00000000:0000ac59`、另一次启动的 `00000000:0000abc4`、高 32 位非 0 的一例；`D3D11_RESOURCE_DIMENSION` 的五个取值与表外的取值对三个建对象入口的矩阵（只有维度与入口相符的通过）；`D3D11_USAGE` 的四个取值（只拒 `IMMUTABLE`）与采样数；`D3D11_RESOURCE_MISC_FLAG` 里与共享有关的三位；格式表的 41 行逐个对照 `dxgiformat.h` 与 `cl.h` 的原值（前 37 行按规范表的顺序），每行的通道顺序与类型都是 rusticl `validate_image_format` 收的搭配（另核判定本身：`CL_RGBA` + `CL_UNORM_INT_101010` 与 `CL_BGRA` + `CL_UNORM_SHORT_555` 判为不合法），DXGI 取值不重复，另加八个表外的格式（含三通道的 6、`B5G5R5A1_UNORM` 的 86 与 `B8G8R8X8_UNORM` 的 88）；拷贝式影子的选路：CTS d3d11 组的二维 9 组（`MiscFlags = 0`）走 GPU 影子，缓冲（`DEFAULT` 与 `DYNAMIC`）与三维纹理走 CPU 暂存，带 NT 共享标志的单子资源纹理（含键控互斥）零拷贝，NT 共享的多 mip、多层与旧式 `MISC_SHARED` 走 GPU 影子；子资源号解成 mip、层与宽高深（CTS 的 128×128×4×6 号 23、256×256 完整链号 1 与 3、15×37 的 mip 1、三维 128×256×64 与 512×64×32 的 mip 2），完整链层数与 mip 边长；紧排大小的溢出、`Map` 行距与层距的核对、三层带填充的按行重排来回一遍；子资源号：单 mip 单层的纹理只收 0、拒三个表外的值，4 mip 4 层的纹理收 15、拒 16，三维纹理按 mip 层判，mip 层数为 0 时不拒，上限按 64 位乘积算；各类原因文字（含选路理由）互不相同、都是 ASCII。改动前的头文件没有选路、用法与解码这几个函数，这些用例在改动前编不过。输入的来源写在用例旁。入口在应用线程上等什么与拷回这一步要不要做（`test_entry_wait`）：共享栅栏且 D3D 一侧已排好 `Wait`、没有要拷回的对象时立即返回，等待表里有未置位的用户事件时结果不变（等它等于自己等自己），有要拷回的对象或这条同步路没有 GPU 保序时等本队列此前提交的工作，用户同步这条路不等；`rusticl_d3d_copy_back` 只在读回跑过且对象要拷回时为真。同一组用例在 `rusticl_d3d10_test.c` 与 `rusticl_dx9_test.c` 里各有一份。

运行方法：先编出 x64 档，单测的 exe 与 DLL 同属这个构建目录；编完在构建目录里只运行这一项。

```
pwsh -File mesa\build-opencl.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir mesa\build\opencl-x64

cd mesa\build\opencl-x64
meson test rusticl_d3d11
```

实际运行的结果：

```
1/1 rusticl - mesa:rusticl_d3d11 OK              0.18s

Ok:                1   
Fail:              0   
```

日志里 `result: exit status 0`，被测程序的 stdout 是 `rusticl_d3d11: all checks passed`。

第一步的 `build-opencl.ps1` 只编 DLL、不运行 `meson test`；这条单测的结果只由 `meson test rusticl_d3d11` 给出。

同步状态另有一项主机单测 `rusticl_d3d11_sync`，源文件 `rusticl_d3d11_sync_test.c`，与 `rusticl_d3d11.c` 一起编、链 `d3d11.lib`，注册条件与 `rusticl_d3d11` 相同。它先用假 COM 对象测 `rusticl_d3d11_sync_init` 的失败分支，再在 WARP 设备上建真实的 D3D11 设备，调 `rusticl_d3d11_sync_init` 建 acquire 栅栏、调 `rusticl_d3d11_sync_create_release_fence` 建 release 栅栏；另外两台 WARP 设备按 NT 句柄打开这些栅栏，各代替一个 CL 队列。用例：

- 失败分支的引用：假设备、假立即上下文、假 4 代上下文与假栅栏各带引用计数，假栅栏的 `CreateSharedHandle` 回 `E_ACCESSDENIED`。`sync_init` 要退回事件查询（原因 `ID3D11Fence::CreateSharedHandle failed`、`hresult` 为 `0x80070005`、不交出句柄），4 代上下文与栅栏的引用回到 0，立即上下文与设备各多一份；`sync_destroy` 之后都回到初值。这一项不要 WARP。
- 资源的设备：在一台 WARP 设备上建一张纹理，按这台设备（`ID3D11Device` 与 `ID3D11Device5` 两种接口）判为同一台，按另一台 WARP 设备判为另一台；资源或设备为空时回原因；判定前后两台设备与纹理的引用计数不变。
- 设备源取 LUID：`rusticl_d3d11_adapter_luid` 以 `CL_D3D11_DEVICE_KHR` 为源（经 `QueryInterface(IID_IDXGIDevice)` 查询适配器）与以该适配器为源取到的 LUID 相同。
- acquire：立即上下文里先排一次清屏、不冲刷，再在 acquire 栅栏上取点 1、调 `rusticl_d3d11_sync_signal(1)`，之后本线程不再调 D3D11；acquire 栅栏要在 2 秒内到 1。随后调 `rusticl_d3d11_sync_acquire_handle` 为 acquire 栅栏另取一个 NT 句柄（代替上下文里第二台 CL 设备的导入），另一台对端设备按它打开后，完成值要不小于 1，即看到的是同一个栅栏。
- release：在 release 栅栏上取点 1、调 `rusticl_d3d11_sync_wait(1)`（此时对端尚未推点），再排一个事件查询并冲刷；对端推点之前 200 毫秒内查询不许完成，对端推到 1 之后 2 秒内要完成。
- release 之后紧接着 acquire：先排 `Wait(release 栅栏, 2)` 与 `Signal(acquire 栅栏, 2)`，对端此后才推 release 栅栏的 2。对端的 `Signal` 要成功，acquire 栅栏在对端推点之前 200 毫秒内不许到 2，之后 2 秒内要到。两个方向共用一个栅栏时，对端这次 `Signal` 回 `E_INVALIDARG`，D3D11 一直停在 `Wait` 上。
- 两个队列交错 release：两个 release 栅栏 A、B 各由一台对端设备代替一个队列，点按 A、B、A、B 交错分配，每次都排 D3D11 的 `Wait`；两个栅栏上的点都要是 1、2。A 的对端不推点（A 的 release 一直不完成）时，B 的对端推 1、2 都要被收下、2 秒内到 2，A 的完成值仍是 0，D3D11 在这些 `Wait` 之后的事件查询 200 毫秒内不许完成；A 的对端推 1、2 之后 2 秒内要完成，两个栅栏随后都判为空闲。这一项对照的做法是几个队列共用一个 release 栅栏、推 w 之前先等 w - 1：那样 B 一直等 A，A 随后推的较小点还会被系统拒绝。
- CPU 等 acquire 栅栏：`rusticl_d3d11_sync_acquire_fence_object` 取 acquire 栅栏的一份引用；`rusticl_d3d11_fence_cpu_wait` 在已到的点上 100 毫秒内返回；再取一点，另一线程 300 毫秒后持锁 `rusticl_d3d11_sync_signal`，本线程的等待要在这之后返回且返回 `NULL`，对端看到的完成值不小于这一点。空栅栏回原因文字。
- 并发取点：4 个线程各 5000 次持锁在一个 release 栅栏上取点，点不重复、不越界；只退最后取的点，退后再取得到同一点；退别的点、退到另一个栅栏都被拒；这个栅栏取过之后，另一个 release 栅栏与 acquire 栅栏的第一个点仍是 1；有未推的点时栅栏不判为空闲，毁它时等满超时（10 毫秒）回 -1。
- 诊断（只打印，不判）：另建一个共享栅栏，排一次清屏后直接 `Signal`、不 `Flush`，看运行时是否自行交出信号（`rusticl_d3d11_sync_signal` 自身在 `Signal` 之后 `Flush`），打印 `diag: Signal without Flush reached point 1 within 2000 ms` 或 `did NOT reach`。另在对端设备上建一个共享栅栏，先 `Signal(5)` 到点、再 `Signal(3)`，打印两次的 HRESULT 与完成值；电脑实测为 `diag: Signal(5) hr=0x00000000 then Signal(3) hr=0x80070057, completed value 5`。

机器上没有 WARP、或运行时不支持共享栅栏时，假对象一项照判，通过时回 77，meson 记为跳过。运行：`meson test rusticl_d3d11_sync`（在 x64 档的构建目录里）。被测程序通过时的 stdout 末行是 `rusticl_d3d11_sync: all checks passed`。

拷贝式影子的 COM 一侧另有一项主机单测 `rusticl_d3d11_copy`，源文件 `rusticl_d3d11_copy_test.c`，与 `rusticl_d3d11.c` 一起编、链 `d3d11.lib`，注册条件与 `rusticl_d3d11` 相同。在 WARP 设备上建不带共享标志的资源，调 `rusticl_d3d11_copy_*`，用自己的 `STAGING` 读回核对：

- 同步状态：`rusticl_d3d11_sync_init_context` 对空设备回失败与原因；建好后能拷，销毁后设备的引用回到初值。
- CPU 暂存，缓冲：4100 字节的 `DEFAULT` 与 `DYNAMIC` 缓冲，下载等于初值，改过的主机数据上传后应用缓冲读回相同；主机缓冲小一字节、主机指针为空、暂存对象调影子的拷贝、同步状态为空都拒绝。
- CPU 暂存，二维：37×13、3 mip、2 层的 `R8G8B8A8_UNORM` 纹理取 mip 1、层 1（18×6）；15×7 的 `R8G8_UNORM`（行 30 字节，`Map` 的行距必有填充）。上传后只有这个子资源变，其余子资源不变。
- CPU 暂存，三维：9×5×4、2 mip 的 `R16_UINT` 纹理，mip 0 与 mip 1（4×2×2）各一遍，核对层距的重排。
- GPU 影子：64×32、2 mip 的 `R8G8B8A8_UNORM` 纹理（`SHADER_RESOURCE | RENDER_TARGET`，`MiscFlags = 0`）取 mip 1。影子按 NT 句柄由 `ID3D11Device1::OpenSharedResource1` 打开（代替 CL 一侧），形状是单 mip、单层的 32×16、带 `SHARED_NTHANDLE`；拷入后等于应用的 mip 1；在打开的纹理上写新数据，拷回后应用的 mip 1 是新数据、mip 0 不变。拷贝对象销毁后应用资源的引用回到初值。
- 诊断（只打印，不判）：格式表 41 个格式在 WARP 上各建一张 4×4 影子，打印被拒的格式。电脑上的读数：`refused DXGI formats: 16(0x80070057) 17(0x80070057) 18(0x80070057) 85(0x80070057); 37 of 41 shadows created`。

机器上没有 WARP 时回 77，meson 记为跳过。被测程序通过时的 stdout 末行是 `rusticl_d3d11_copy: all checks passed`。改动前的 `rusticl_d3d11.c` 没有这组函数，这一项在改动前编不过。

rusticl 的 Rust 一侧（线程归属、按设备的 acquire 栅栏表、release 栅栏表与按设备的接手、上下文销毁时的总时限、release 的冲刷与失败时的收尾，以及选路、影子与暂存对象的生命期、拷贝插在三条同步路里的位置）在 Windows 上没有能运行的单测，由开发板上的 `clinterop` 与 CTS 的 d3d11 组判，见 [testing.md](testing.md)。

## 实现位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/rusticl/rusticl_d3d11.h` | 设备源、设备集、对象与 LUID 的判定，LUID 的字节序；资源维度与入口、用法、采样数、子资源号与格式表的判定；资源选路、子资源号解码、紧排大小、`Map` 行距核对与按行重排；只依赖标准头，主机单测包含它 |
| `src/gallium/frontends/rusticl/rusticl_d3d11.c` | COM 调用：取适配器 LUID、加减 COM 引用、取资源描述、判资源是不是上下文的设备建的、取与关 NT 共享句柄；建 GPU 影子与 `STAGING`、立即上下文上的拷入拷出与 `Map`（`rusticl_d3d11_copy_*`）、只有立即上下文的同步状态（`rusticl_d3d11_sync_init_context`）；只在 Windows 编 |
| `src/gallium/frontends/rusticl/rusticl_d3d11_test.c` | 判定、格式表、选路、子资源解码、重排与 LUID 字节序的主机单测，注册在同目录的 `meson.build` |
| `src/gallium/frontends/rusticl/rusticl_d3d11_copy_test.c` | 拷贝式影子的主机单测：WARP 设备上缓冲、二维与三维的 CPU 暂存来回拷，二维 GPU 影子按 NT 句柄打开后两个方向各拷一次 |
| `src/gallium/frontends/rusticl/rusticl_d3d11_sync_test.c` | 同步状态的主机单测：失败分支的引用（假 COM 对象），以及 WARP 设备上 acquire 的信号不冲刷也到点、release 的等待排在对端推点之前、两个队列的 release 互不等待 |
| `src/gallium/frontends/rusticl/core/event.rs`、`core/queue.rs`、`api/event.rs` | 依赖失败时执行的收尾工作（`Event::set_fallback`），release 用它在失败时照样推共享栅栏 |
| `src/gallium/frontends/rusticl/core/d3d11.rs` | 判定结果换成 CL 错误码与日志行，持有设备引用的对象，共享句柄的持有与关闭；选路与选路日志，影子与暂存对象（`Shadow`）的生命期与 CL 一侧的读写，持 `InteropLock` 的拷入拷出 |
| `src/gallium/frontends/rusticl/api/memory.rs` | 三个建档入口（按选路建零拷贝、GPU 影子或 CPU 暂存的对象）、两项查询与 acquire、release（三条同步路里插拷贝） |
| `src/gallium/frontends/rusticl/api/kernel.rs` | 内核参数里用未 acquire 的对象时拒绝 |
| `src/gallium/frontends/rusticl/core/memory.rs`、`src/gallium/frontends/rusticl/core/d3d_share.rs`、`src/gallium/frontends/rusticl/core/context.rs` | 对象上记下的资源指针、子资源号与拷贝式对象（`core/d3d_share.rs` 的 `D3DShare::D3D11` 的 `shadow`；`core/memory.rs` 的 `MemBase` 与带登记的 `new_buffer_d3d`）；整个进程一张的登记表、取得状态、内核入队检查与原因文字（`core/d3d_share.rs` 的 `D3DShare`、`check_use`、`check`、`reason_text`），对象销毁时去掉登记并放掉资源引用；上下文里的 D3D11 设备引用与 acquire、release 的同步状态（`core/context.rs`） |
| `src/gallium/frontends/rusticl/api/platform.rs` | `clGetDeviceIDsFromD3D11KHR` |
| `src/gallium/frontends/rusticl/api/context.rs` | 上下文属性与两项上下文查询 |
| `src/gallium/frontends/rusticl/api/icd.rs` | 六个 D3D11 入口的取法与分发表、icd2 查询里的表项 |
