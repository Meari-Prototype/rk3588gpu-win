# D3D9 媒体表面与 D3D10 共享的外部规则

- 文档号：`CMP-FEAT-DX9`。

本文件收本模块依据的外部规则与出处，不写本项目的做法：OpenCL 规范对 `cl_khr_d3d10_sharing` 与 `cl_khr_dx9_media_sharing` 的规定、D3D10 与 D3D9Ex 对共享资源的规定、D3DKMT 的全局共享句柄。本项目的做法见 [README.md](README.md)、[design.md](design.md) 与 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## OpenCL 规范

### 设备查询

`clGetDeviceIDsFromD3D10KHR` 与 `clGetDeviceIDsFromDX9MediaAdapterKHR` 把 D3D 的设备对上本平台的 OpenCL 设备，都要求返回的设备与调用方给出的 D3D 对象在同一个适配器上。

| 项 | 规则 | 出处 |
|---|---|---|
| D3D10 的设备源 | `CL_D3D10_DEVICE_KHR`（对象是 `ID3D10Device`）与 `CL_D3D10_DXGI_ADAPTER_KHR`（对象是 `IDXGIAdapter`） | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2778-2795] |
| D3D10 的设备集 | `CL_PREFERRED_DEVICES_FOR_D3D10_KHR` 与 `CL_ALL_DEVICES_FOR_D3D10_KHR` | 同上 |
| D3D10 的错误码 | `CL_INVALID_PLATFORM`、`CL_INVALID_VALUE`、`CL_INVALID_D3D10_DEVICE_KHR`、`CL_DEVICE_NOT_FOUND` | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2817-2833] |
| D3D9 的适配器类型 | `CL_ADAPTER_D3D9_KHR`、`CL_ADAPTER_D3D9EX_KHR`、`CL_ADAPTER_DXVA_KHR`，每项可以不同 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2636-2641] |
| D3D9 的设备集 | `CL_PREFERRED_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR` 与 `CL_ALL_DEVICES_FOR_DX9_MEDIA_ADAPTER_KHR` | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2642-2645] |
| D3D9 的错误码 | `CL_INVALID_PLATFORM`、`CL_INVALID_VALUE`、`CL_DEVICE_NOT_FOUND`；对象无效归 `CL_INVALID_VALUE` | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2695-2718] |
| 返回台数 | `num_entries` 与 `devices` 的组合决定写几台；`num_devices` 回实际台数 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:2646-2657] |

规范允许实现不必支持全部适配器类型：`CL_ADAPTER_DXVA_KHR` 的 `IDXVAHD_Device` 只继承 `IUnknown`，没有取得 D3D 适配器的方法，实现判不出它在哪个适配器上时可以拒绝这一项 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:4778]。本实现因此不支持 DXVA。

### 上下文

| 项 | 规则 | 出处 |
|---|---|---|
| D3D10 的设备属性 | `CL_CONTEXT_D3D10_DEVICE_KHR`（0x4014），值是 `ID3D10Device`；可选，缺省值 `NULL` | [参考: ext-src\opencl-docs\api\cl_khr_d3d10_sharing.asciidoc:39-42] |
| D3D10 与别的互操作同时指定 | 与非空的 `CL_CONTEXT_D3D11_DEVICE_KHR` 或 `CL_GL_CONTEXT_KHR` 同时给出时回 `CL_INVALID_OPERATION` | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3469-3482] |
| D3D10 的上下文查询 | `CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR`（0x402C）是查询项，类型 `cl_bool`；`CL_CONTEXT_D3D10_DEVICE_KHR` 不是查询项 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3908-3918、3936-3946] |
| D3D9 的适配器属性 | `CL_CONTEXT_ADAPTER_D3D9_KHR`、`CL_CONTEXT_ADAPTER_D3D9EX_KHR`、`CL_CONTEXT_ADAPTER_DXVA_KHR`，值是相应类型的设备指针 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3275-3291] |
| D3D9 属性之间的互斥 | 上下文只能建在一个媒体适配器上，资源只能与那个适配器共享；同时指定两个 D3D9 属性时规范未规定错误码，本实现取 `CL_INVALID_OPERATION`，与 D3D10、D3D11 一节"与另一个图形 API 的互操作同时指定"同码，这是实现的取舍。与 D3D10、D3D11、OpenGL 的互操作同时指定时回这个码 | [参考: ext-src\opencl-docs\api\cl_khr_dx9_media_sharing.asciidoc:22-24、opencl_platform_layer.asciidoc:3469-3482、3483-3496] |
| D3D9 的上下文查询 | 三个 D3D9 属性都不是 `clGetContextInfo` 的查询项 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3870-3932] |

实现要求上下文里的每台 OpenCL 设备与 D3D 设备在同一个适配器上时，可以在建上下文时按适配器 LUID 核对并回 `CL_INVALID_D3D10_DEVICE_KHR` 或 `CL_INVALID_DX9_MEDIA_ADAPTER_KHR`。规范把这两个码列在建上下文与建对象的错误表里，见下面的"建对象"。

### 建对象

| 项 | 规则 | 出处 |
|---|---|---|
| D3D10 建对象的错误表 | `CL_INVALID_CONTEXT`、`CL_INVALID_VALUE`、`CL_INVALID_D3D10_RESOURCE_KHR`、`CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`、`CL_OUT_OF_HOST_MEMORY`、`CL_INVALID_OPERATION` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:4912-4923] |
| D3D10 缓冲的一种专门拒绝 | 资源的用途是 `D3D10_USAGE_IMMUTABLE` 时回 `CL_INVALID_D3D10_RESOURCE_KHR` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1904-1909] |
| 只收共享资源 | 实现可以要求资源按共享标志建，并在 `CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR` 里如实报出 | [参考: ext-src\opencl-docs\api\cl_khr_d3d10_sharing.asciidoc:71-100] |
| D3D9 建对象的错误表 | `CL_INVALID_CONTEXT`、`CL_INVALID_VALUE`、`CL_INVALID_DX9_MEDIA_SURFACE_KHR`、`CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`、`CL_INVALID_OPERATION`、`CL_OUT_OF_HOST_MEMORY` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:4814-4843] |
| D3D9 的格式表 | `D3DFMT_A8R8G8B8`、`D3DFMT_A8B8G8R8`、NV12 的两个平面与 YV12 的三个平面，各给出 OpenCL 通道顺序与通道类型 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:3418-3460] |
| D3D9 的平面 | NV12 取 0（亮度）与 1（色度）；其余格式只取 0 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:4788-4797] |
| D3D10 的查询 | `CL_MEM_D3D10_RESOURCE_KHR` 与 `CL_IMAGE_D3D10_SUBRESOURCE_KHR`；对象不是由 D3D10 资源建的时候各自的码 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6844-6850、4737-4742] |
| D3D9 的查询 | `CL_MEM_DX9_MEDIA_ADAPTER_TYPE_KHR`、`CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR`、`CL_IMAGE_DX9_MEDIA_PLANE_KHR` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6764-6779、6839-6843、4685-4693、4732-4736] |

### 取得与释放

| 项 | 规则 | 出处 |
|---|---|---|
| 0 个对象的空调用 | `num_objects` 为 0 且 `mem_objects` 为 `NULL` 时什么也不做、回 `CL_SUCCESS` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7241-7242、7323-7324] |
| 个数与对象表不一致 | `num_objects` 为 0 而表不为 `NULL`、或大于 0 而表为 `NULL`，回 `CL_INVALID_VALUE` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7245-7246] |
| D3D10 的错误表 | `CL_INVALID_MEM_OBJECT`、`CL_INVALID_COMMAND_QUEUE`、`CL_INVALID_CONTEXT`、`CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR`、`CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR`、`CL_INVALID_EVENT_WAIT_LIST` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7244-7263、7326-7345] |
| D3D9 的错误表 | 同上，换成 `CL_DX9_MEDIA_SURFACE_ALREADY_ACQUIRED_KHR` 与 `CL_DX9_MEDIA_SURFACE_NOT_ACQUIRED_KHR` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7065-7089、7147-7169] |
| 同步的承诺 | 取得之前 D3D 一侧的命令要已完成；释放之后 D3D 一侧的命令排在 CL 的写之后 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7048-7063、7131-7145] |

两个专用码的取值在 `cl_d3d10.h` 与 `cl_dx9_media_sharing.h`：`CL_INVALID_D3D10_DEVICE_KHR` 是 -1002、`CL_INVALID_D3D10_RESOURCE_KHR` 是 -1003、`CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR` 是 -1004、`CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR` 是 -1005，D3D9 的四个是 -1010～-1013。D3D11 的一套是 -1006～-1009，两套不重号，报错时不能混写。

## D3D10

| 规则 | 出处 |
|---|---|
| 共享标志是 `D3D10_RESOURCE_MISC_SHARED`（0x2）。能共享的只有二维、不带 mipmap 的纹理 | [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\ne-d3d10-d3d10_resource_misc_flag.md:63-65] |
| WARP 与 REF 设备不支持共享资源，带这个标志建资源会失败 | [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\ne-d3d10-d3d10_resource_misc_flag.md:67] |
| `IDXGIResource::GetSharedHandle` 交出的是 D3DKMT 的全局共享句柄，不是 NT 句柄，不能用 `CloseHandle` 或 `DuplicateHandle`；资源没带共享标志时这一步失败 | [参考: ext-src\ms-sdk-api-d3d-share-interop\nf-dxgi-idxgiresource-getsharedhandle.md:74-80] |
| 文理的子资源号按 `mip + 数组层 × MipLevels` 算（`D3D10CalcSubresource`） | [SDK: um\d3d10.h 的 `D3D10CalcSubresource`] |
| `D3D10CreateDevice1` 的适配器是 `IDXGIAdapter`，功能等级取 `D3D10_FEATURE_LEVEL_10_0` 等 | [SDK: um\d3d10_1.h:139-150、189-195] |
| 资源的维度是 `D3D10_RESOURCE_DIMENSION_BUFFER`（1）与 `_TEXTURE2D`（3） | [SDK: um\d3d10.h:705-707] |

## D3D9Ex

| 规则 | 出处 |
|---|---|
| 共享资源必须建在 `D3DPOOL_DEFAULT`；创建时 `pSharedHandle` 指向一个 `NULL`，API 回填句柄；打开别人的共享资源时 `pSharedHandle` 指向那个句柄 | [参考: ext-src\ms-win32-d3d9ex-sharing\dx9lh.md:80-86] |
| 打开共享资源要用与创建时相同的 API（`CreateRenderTarget` 建的只能用 `CreateRenderTarget` 打开） | [参考: ext-src\ms-win32-d3d9ex-sharing\dx9lh.md:92] |
| 可锁的渲染目标在部分硬件上无法共享 | [参考: ext-src\ms-win32-d3d9ex-sharing\dx9lh.md:94] |
| 读渲染目标的内容用 `GetRenderTargetData`，不要锁渲染目标本身 | [参考: ext-src\ms-sdk-api-d3d-share-interop\nf-d3d9-idirect3ddevice9-createrendertarget.md:94] |
| 只有创建共享资源的进程能锁它；跨进程共享的表面没有同步机制，用事件查询或锁来同步 | [参考: ext-src\ms-win32-d3d9ex-sharing\dx9lh.md:96-97] |
| `CreateOffscreenPlainSurface` 的 `pSharedHandle` 与 `CreateRenderTarget` 同义；池、格式与尺寸要与创建时一致 | [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3ddevice9-createoffscreenplainsurface.md:100-110] |
| `IDirect3D9Ex::GetAdapterLUID` 按适配器序号回 `LUID`，用来把 D3D9 设备对上别的 API 的设备 | [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3d9ex-getadapterluid.md:60-72] |
| `IDirect3DDevice9::GetCreationParameters` 回 `AdapterOrdinal`，`GetDirect3D` 回创建它的 `IDirect3D9` | [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3ddevice9-getcreationparameters.md:73-75]、[参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3ddevice9-getdirect3d.md:52-62] |
| `D3DVALUE` 是 0～1 的浮点；`D3DCOLOR` 是 0xAARRGGBB，`ColorFill` 用它填一张渲染目标 | [SDK: shared\d3d9types.h 的 `D3DCOLOR_ARGB`] |
| DXVA-HD 的设备由 `DXVAHD_CreateDevice` 建，输入是 `IDirect3DDevice9Ex` 与 `DXVAHD_CONTENT_DESC`；适配器不报 `D3DCAPS3_DXVAHD` 时无法创建 | [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-dxvahd-dxvahd_createdevice.md:60-80] |
| `D3DFMT_A8R8G8B8` 是 21、`D3DFMT_X8R8G8B8` 是 22；NV12 是四字符码 `'NV12'` | [SDK: shared\d3d9types.h:1378-1379]、[SDK: shared\d3d9types.h 的 `MAKEFOURCC`] |

## D3DKMT

| 规则 | 出处 |
|---|---|
| `D3DKMT_HANDLE` 是 32 位无符号整数，全局共享句柄落在它的范围内 | [SDK: shared\d3dukmdt.h:367] |
| 按全局共享句柄打开资源用 `D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource2` | [SDK: shared\d3dkmthk.h:5886、5903] |
| 全局共享句柄不是内核对象句柄，不能 `CloseHandle`；它的有效期跟随底层显存，资源在任一设备上还开着就有效 | [参考: ext-src\ms-sdk-api-d3d-share-interop\nf-dxgi-idxgiresource-getsharedhandle.md:74-76] |
| 从显示设备名取适配器 LUID 用 `D3DKMTOpenAdapterFromGdiDisplayName`，用完 `D3DKMTCloseAdapter` | [SDK: shared\d3dkmthk.h:2492-2498、2569-2572] |

## 出处的本地路径

| 文件 | 内容 |
|---|---|
| `ext-src\opencl-docs\api\cl_khr_d3d10_sharing.asciidoc` | 扩展规约：新增与修改的接口、`CL_CONTEXT_D3D10_DEVICE_KHR`、Issues |
| `ext-src\opencl-docs\api\cl_khr_dx9_media_sharing.asciidoc` | 扩展规约：适配器类型与设备集、接口清单 |
| `ext-src\opencl-docs\api\opencl_platform_layer.asciidoc` | 平台层：设备查询与上下文属性的错误表 |
| `ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc` | 运行时层：建对象、查询、取得与释放的错误表与同步承诺 |
| `ext-src\ms-sdk-api-cl-dx9-d3d10\` | D3D10、D3D9 与 DXVA-HD 的接口文档 |
| `ext-src\ms-sdk-api-d3d-share-interop\` | 共享句柄与 D3D9 查询的接口文档 |
| `ext-src\ms-win32-d3d9ex-sharing\dx9lh.md` | Windows Vista 起的共享资源规则 |
| `C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\` | SDK 头：`um\d3d10.h`、`um\d3d10_1.h`、`shared\d3d9.h`、`shared\d3d9types.h`、`shared\d3dukmdt.h`、`shared\d3dkmthk.h` |
