# 外部内存与信号量的做法

- 文档号：`CMP-FEAT-EXTM`。

本节写本项目在 rusticl 与 gallium panfrost 里实现 `cl_khr_external_memory` 与 `cl_khr_external_semaphore` 的做法，以及取不到的项为什么取不到。外部规则见 [platform.md](platform.md)；D3D11 互操作一侧见 [D3D11 互操作的设计](../d3d11-sharing/design.md)。

依据里的代码路径相对 mesa 源码树 `src/`；`driver/` 与 `docs/` 相对主仓库。

## 报什么

- 内存：`cl_khr_external_memory` 与 `cl_khr_external_memory_win32`，只在 Windows 报。句柄类型只报 `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR`（NT 句柄）。
- 信号量：`cl_khr_external_semaphore` 与 `cl_khr_external_semaphore_dx_fence`，句柄类型只报 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）。D3D11 与 D3D12 栅栏的共享句柄都归这一种，导入与导出都用它；按它导入的信号量，等待与信号的取值由应用给，本进程建的与建来导出的不要取值。不透明句柄（`CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR` 与它的两个变体）不报也不收：规范只说这种句柄"在 OpenCL 与兼容 API 之外用处有限" `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13936-13937]`，D3D 的栅栏接口没有按它打开的路，因此它不能表达栅栏的取值 `[推断]`。`cl_khr_external_semaphore_win32` 与 `cl_khr_external_semaphore_sync_fd` 同样不报。接口与拒绝原因见 [reference.md › 信号量](reference.md#信号量)。
- 内存的三个查询项都填这一种类型：平台侧、设备侧的导入类型表，以及"图像按线性导入"的类型表 `[SDK: include/CL/cl_ext.h:1891-1895]`。
- 取得与释放两个入口 `clEnqueueAcquireExternalMemObjectsKHR`、`clEnqueueReleaseExternalMemObjectsKHR` 在 Windows 上记"由 CL 持有"的状态并入队，不做跨 API 同步，行为与拒绝条件见 [reference.md › 同步](reference.md#同步)。
- 报扩展要求设备的屏提供 `resource_from_handle` 与 `get_device_luid` 两个回调，即屏在 WDDM 适配器上（`mesa/pipe/screen.rs` 的 `supports_external_memory_import`）。x64 档的 llvmpipe 有前一个回调、没有后一个：它在 Windows 上用 null 软件 winsys，`displaytarget_from_handle` 恒回空，按 NT 句柄导入必失败，因此不报 `[参考: src/gallium/winsys/sw/null/null_sw_winsys.c:109-115]`。

## 缓冲与图像怎么导入

| 对象 | 导入路径 | 判定 |
|---|---|---|
| 缓冲 | `clCreateBufferWithProperties` 带 `CL_MEM_DEVICE_HANDLE_LIST_KHR` 与 NT 句柄，走按 NT 句柄打开分配那条路 | 对象大小不超过分配大小；偏移为 0；不看行距 |
| 二维图像 | `clCreateImageWithProperties` 带同样的属性，导入成线性布局的二维图像 | 单 mip、单 array、无多重采样；格式在下面的表内；行距取建侧的值；`行距 × 高` 不超过分配大小 |
| 三维图像 | 不导入 | 线性布局与多层的组合建侧不提供，见 `src/gallium/frontends/d3d10umd/Resource.cpp` |

导入后图像的行距、大小与格式都取自打开时核过的表面描述，不按应用给的值重算。理由与 Vulkan 驱动导入交换链纹理相同，见 `src/panfrost/vulkan/panvk_ext_mem_win32.h`。

上表的格式一项只说 D3D11 一侧（头部一路）：8 种线性格式的对照表在"图像格式的对照与收的范围"一节。本项目的 Vulkan 驱动导出的分配按描述块还原，格式按块几何（块宽、块高、每块字节数）与模板比，不受这 8 种限制，见"头部无效、描述块带 VK_EXPORT 的分配"一节。

### 全局共享句柄

Windows 上 `WINSYS_HANDLE_TYPE_SHARED` 表示 D3DKMT 的 32 位全局共享句柄：D3D10 建资源带 `D3D10_RESOURCE_MISC_SHARED`、D3D9Ex 的 `pSharedHandle` 给出的都是这一种。接口把它放在 `winsys_handle.handle`，`panfrost_resource_from_handle` 截成 32 位交给 kmod 的按全局共享句柄打开入口（用 `D3DKMTQueryResourceInfo` 查询长度、用 `D3DKMTOpenResource2` 打开分配），其后的两级私有数据核对、格式与大小判定与 NT 句柄同一条，见 `src/panfrost/lib/kmod/pan_wddm_xport.h` 的 `pan_wddm_kmod_bo_import_shared_global_handle`。句柄的高 32 位不为 0、或截断后为 0 时按原因拒绝。D3D 用户态驱动不传这一种：它传 WDDM 分配句柄，另有一处按 WIN32 句柄传内核资源句柄，见 `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp`。因此这一支只服务传入 D3D10 或 D3D9Ex 共享表面的调用方。

### NV12 平面

资源级私有数据的格式是 NV12（DXGI 103）时，一张表面按平面导入两次：`winsys_handle.plane` 为 0 导入亮度平面（`R8_UNORM`，宽 × 高），为 1 导入色度平面（`R8G8_UNORM`，半宽 × 半高），其余值按拒绝处理。行距取私有数据的 `Pitch`，不按宽度重算；色度平面的起点等于行距 × 对齐高度，对齐高度在 `BindFlags` 带解码位（`D3D11_DDI_BIND_DECODER`，值 0x200 `[SDK: um/d3d10umddi.h:348]`）时为 `align(Height, 64)`，否则为 `Height`，与 `src/rockchip/vcore/VideoFormatLayout.h` 的 `vfmtComputeLayout` 同一规则。起点写进资源布局的起点，平面要到的末端（色度平面为起点加行距 × 对齐高度 ÷ 2）与分配按字节精确比较：少一字节即拒绝。两个平面引用同一块 BO，kmod 按分配句柄去重，引用计数由 BO 自己管，不另开一份分配。宽高为奇数、模板格式不是该平面的格式、模板宽高不等于平面宽高各写原因拒绝。YV12 不收，P010 与 YUY2 仍按线性表外的格式拒绝。

## 没有表面描述的分配

OpenGL 一侧经 mesa 的 GL 互操作接口交出的是 NT 句柄，不是 D3D 用户态驱动建的共享资源：PanVK 导出的分配没有 `RKG_SURF_PRIV`，资源级私有数据的前 56 字节（头部）全 0，其后另带描述块。kmod 按 NT 句柄打开时按头部把它报成"没有表面描述"（`pan_wddm_shared_import.head_valid` 为假），只交回分配字节数（分配级私有数据 `RKG_ALLOC_PRIV2.Size`，照旧必核）与资源级私有数据全文（`pan_wddm_shared_import` 的 `res_priv` 与 `res_priv_size`）。头部无效的分配在 gallium panfrost 里按资源级私有数据分三路：描述块带 `VK_EXPORT`（`PAN_WDDM_SHARED_DESC_F_VK_EXPORT`）时按描述块还原资源与布局，见下面"头部无效、描述块带 VK_EXPORT 的分配"一节；没有本驱动导出的描述块时按 `winsys_handle` 给出的行距、偏移、修饰符与模板算布局，见本节其余各段（D3D11 建的共享纹理只有 56 字节头部，走的也是这一路）。入口是 `panfrost_resource_from_handle`，判定写在 `pan_resource_ext_mem_win32.h` 的纯函数里。

有表面描述与没有表面描述两路在同一个入口分岔，依据是 kmod 打开的结果，不看调用方传来的修饰符：分配本身是事实的来源，同一句柄可能来自 D3D11 建的共享纹理（有描述）或 GL 互操作导出的分配（没有描述），只有打开之后才知道。两种来源共用一次打开，打开回来再按 `head_valid` 分路。有描述的一路拒绝原因文字与原来相同，判定次序有一处改动：句柄非空的检查移到目标与层数之前，目标与层数的拒绝在打开分配之后才做（GL 一路收的目标比有描述一路多，要先知道打开回来的 `head_valid`）；末尾另核句柄给出的布局与描述是否一致（见下）。kmod 的入口是 `pan_wddm_kmod_bo_import_shared` 的 VK 导入档（`WDDM_SHARED_PRIV_VK_IMPORT`），`panfrost_bo_import_shared_nt` 把期望大小传 0，以分配级私有数据里的值为准。

没有表面描述的一路按下面的次序判定，每步拒绝写对象、字段与取值：

1. 目标。收缓冲、二维、矩形、二维数组、三维与立方体；一维、一维数组与立方体数组不收。
2. 采样数、mip 级数与层数。采样数大于 1 拒绝（GL 一路只收单采样图像，与有描述一路的 `check_layers` 同一口径）；二维与矩形可以有多级 mip；二维数组、三维与立方体只收一级 mip；任何目标上多级 mip 加多层都拒绝。理由：GL 互操作的导出结果只给视图的 `view_numlevels`，不给纹理的 mip 级数，多层纹理的层距依赖级数，导入侧算不对。
3. 修饰符。只收共用布局表里的三行：线性、16x16 交错与 AFBC 0x51；`DRM_FORMAT_MOD_INVALID` 按线性处理。表外的值拒绝并写修饰符原值。
4. 格式。模板格式必须是单平面，多平面格式（例如模板是 NV12）按 `PAN_RESOURCE_EXT_MEM_WIN32_GL_FORMAT_PLANES` 拒绝并写模板格式；单平面格式的纹理还要通过屏的 `is_format_supported`，为假时按 `PAN_RESOURCE_EXT_MEM_WIN32_GL_FORMAT_NOT_SUPPORTED` 拒绝，日志写模板格式与采样数（缓冲不看屏这一项）。
5. 布局。调 `pan_wddm_shared_layout` 算，它是 D3D12 与 gallium 两个前端共用的那一份 WDDM 共享布局函数，不在 gallium panfrost 里另写一份。显式行距只在单级、单层、单采样的二维（含矩形）上传入，其余形状按隐式布局从分配起点排。
6. 大小。布局总长加 `winsys_handle.offset` 不超过分配字节数，按字节精确比较，不按页取整；偏移加总长在 64 位上回绕时同样拒绝。线性图像另核行距不小于模板格式与宽度计算出的最小行字节数。

镜像的自检：本进程按句柄与模板建出的布局，要与共用布局函数对同一组属性计算出的布局逐项相同（各级偏移与级大小、行距、层距、总长，由 `pan_wddm_shared_layout_compare` 比）。不同时按不可信输入拒绝，日志写模板、修饰符、行距与第一处不同的字段和两个值。这一步保证导入侧与创建侧对同一块内存的落位理解一致。

有表面描述的一路保留原判定，另加一项句柄与描述的一致性核对（`pan_resource_ext_mem_win32_check_desc_layout`）：描述恒为线性，句柄的修饰符只收线性与 `DRM_FORMAT_MOD_INVALID`；偏移只收 0；行距为 0 表示调用方没给（外部内存与 D3D11 共享这一路都不给），非 0 时必须等于描述的 `Pitch`。不一致时拒绝，日志写句柄给出的行距、偏移与修饰符，以及描述的行距与修饰符；拒绝原因文字不变，判定次序见上一段。

没有表面描述的一路用另一份原因行（`pan_resource_ext_mem_win32_log_reject_gl`）：写对象、句柄、修饰符、模板格式与采样数、目标与宽高深、层数、级数、行距、偏移、要的字节数与分配字节数。同一原因只写第一次，之后每 1000 次补一行计数，与既有的原因行同口径。

### 头部无效、描述块带 VK_EXPORT 的分配

本项目的 Vulkan 驱动导出内存时（`src/panfrost/vulkan/panvk_ext_mem_win32.h` 的 `panvk_ext_mem_win32_pack_export`）把资源级私有数据写成 56 字节头部加 152 字节描述块（`struct pan_wddm_shared_desc`，见 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h`）。除专用分配的线性二维图像另写有效头部外，头部 56 字节全 0；资源类型、缓冲的真实字节数、格式、宽高、层数、mip 级数与布局（布局类别、修饰符、总长、行距、层距、平面 1 起点）全在描述块里，`flags` 带 `VK_EXPORT`。头部无效时按描述块还原，不按 `winsys_handle` 猜布局：描述块在就是这份分配布局的事实来源。

判定分成三步，每步都是纯函数或两个前端共用的那一份：

1. 还原计划。`pan_resource_ext_mem_win32_plan_vk_export` 读 `res_priv`（`res_priv + PAN_WDDM_SHARED_HEAD_BYTES` 起是描述块）算出这份资源是哪一类（缓冲或二维图像）、格式、宽高、层数、级数、采样数、布局类别、修饰符、行距、层距、起点（单平面恒 0）、布局总长与缓冲的真实字节数。次序：私有数据长度与魔数（`'D12S'`）不符时回 `VK_NO_DESC`，表示这一路不适用、照 GL 一路走（D3D11 建的共享纹理只有头部，走的正是这一条）；描述块不带 `VK_EXPORT` 时拒绝——有描述块却不是本驱动写的，退回 GL 一路会按错的行距重算；`pan_wddm_shared_desc_check` 逐字段核（不可信输入，布局类别 4 由它按专门的原因拒绝）；不带资源描述（只建堆）拒绝；资源类型不是缓冲或二维纹理拒绝；布局类别只收线性、16x16 交错与 AFBC 0x51；两平面布局与多采样拒绝。
2. 与模板逐项核（`pan_resource_ext_mem_win32_check_vk_template`）：目标（缓冲要 `PIPE_BUFFER`，图像要 `PIPE_TEXTURE_2D`）、级数、层数、采样数、宽高，以及格式的块几何（`util_format_get_blockwidth` / `get_blockheight` / `get_blocksize`）。格式按块几何比：布局只由块几何决定，族内的 `UNORM` 与 `SRGB` 这类同布局写法算相容，块几何不同则行距与总长都对不上。大小另由 `pan_resource_ext_mem_win32_check_vk_size` 核，按字节精确比，缓冲比 `buffer_byte_size`（真实字节数，32 位的 `width` 装不下 4 GiB 以上的缓冲），图像比布局总长加起点。
3. 布局重算与逐值核对。图像调 `pan_wddm_shared_layout`（D3D12 前端、PanVK 与 gallium 共用的那一份）按描述块的格式、尺寸、级数、层数与修饰符重算；单级单层给显式行距（`strict`），多级 mip 与多层走隐式布局，与 `panfrost_resource_from_handle` 给 `pan_image_layout_init` 的约束一致。算出的六项事实交给三个打开方共用的 `pan_wddm_shared_layout_check` 与描述块比：修饰符、平面数、行距、层距、平面 1 起点与按 4 KiB 取整后的总长任一项不同即拒绝。建出资源之后再按 `pan_wddm_shared_layout_compare` 比一次本进程的布局与重算的布局（各级偏移与级大小、行距、层距、总长）。

描述块记的修饰符真的用上：16x16 交错的分配按交错布局落位，AFBC 0x51 的按 AFBC 布局落位，不再一律写成 `DRM_FORMAT_MOD_LINEAR`。仍然拒的：布局类别 4（`PAN_WDDM_SHARED_LAYOUT_D3D12_REBUILD`，只由 D3D12 用户态驱动打开）、可共享布局表外的修饰符、两平面视频布局（视频按头部一路的平面导入）、一维与三维纹理、多重采样图像，以及目标、级数、层数、采样数、宽高或格式块几何与描述块不同的模板。

这一路用第三份原因行（`pan_resource_ext_mem_win32_log_reject_vk`）：写对象、句柄与句柄类型、模板的目标与格式、宽高深、层数、级数与采样数、描述块一侧的格式、宽高、层数、级数、采样数、布局类别、修饰符、行距、层距、起点、布局总长或缓冲字节数、分配字节数，末尾是原因文字；描述块核不过时另写它交回的字段名、原值与原因短语。同一原因只写第一次，之后每 1000 次补一行计数。样子如下（一张 64×64 RGBA8 的导出，模板给了两级 mip）：

```
panfrost: shared handle vulkan layout import refused, object=resource_from_handle handle_type=WIN32_HANDLE handle=0x2A4 template=TEXTURE_2D R8G8B8A8_UNORM 64x64x1 samples=1 array=1 mips=2 desc=64x64 layers=1 mips=1 samples=1 dxgi_format=28 layout_class=0 modifier=0x0000000000000000 row_pitch=256 slice_pitch=0 offset=0 wanted=16384 buffer_byte_size=0 shared=16384 desc_field=none desc_value=0 desc_reason=none: the template mip levels, layers or samples differ from the exported resource
```

OpenCL 一侧的入口仍只收单级单层的二维图像与缓冲（`src/gallium/frontends/rusticl/core/memory.rs` 在导入前拒 `image_desc.num_mip_levels > 1` 与 `image_array_size > 1`）：`cl_image_desc` 的 `num_mip_levels` 与 `num_samples` 只在 GL 与 D3D11 的子资源导入里有意义，rusticl 的图像对象按单级单层建，因此多级 mip 与多层只在驱动这一层收得住。要按子资源导入一张多 mip 或多层的分配得改 rusticl 的图像对象模型，不在本模块范围；判据里这两例按「导入被拒」判过（`clinterop` 的 `vkexport`），见 [README › 限制](README.md#限制) 与 [testing.md](testing.md) 的 `vkexport` 一行。

这一路不再问屏的 `is_format_supported`（按句柄算布局那一支问）：格式与修饰符的搭配由 `pan_wddm_shared_layout` 里的 `pan_afbc_supports_format` 与 `pan_u_tiled_or_linear_supports_format` 按后端架构判过，建图时 `pan_image_layout_init` 走的是同一组处理表的同一支；格式与模板的比对则由块几何负责。


## 图像格式的对照与收的范围

规范给了 DXGI 格式与 OpenCL 图像格式的对照表 `[推断]`。

这 8 种线性格式取自 Vulkan 驱动的导入表，那张表列的是 WSI 交换链纹理的导入范围，见 `src/panfrost/vulkan/panvk_ext_mem_win32.h`。D3D 建侧不受这 8 种限制：格式经 `FormatTranslate` 转换，能否共享由屏的格式能力与绑定决定，见[跨进程共享资源](../../../d3d-umd/resources/shared-resources/README.md)。本实现只支持这 8 种，是与 Vulkan 驱动保持一致的选择。理由：同一份共享纹理在两侧得到同一个结果，判定表与拒绝原因只有一份。代价：表外的格式在 OpenCL 侧导不进来，即使 D3D 侧已经建成共享分配。

与对照表取交集就是下面这张表。表外的格式一律按 `CL_INVALID_D3D11_RESOURCE_KHR` 或 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 拒绝，日志写 `DXGI_FORMAT` 的数值。

| `DXGI_FORMAT` | 值 | OpenCL 通道顺序与类型 | 依据 |
|---|---|---|---|
| `B8G8R8A8_UNORM` | 87 | `CL_BGRA` + `CL_UNORM_INT8` | `[SDK: shared/dxgiformat.h:100]` `[SDK: include/CL/cl.h:544、565]` |
| `B8G8R8A8_UNORM_SRGB` | 91 | `CL_sBGRA` | `[SDK: shared/dxgiformat.h:104]` `[SDK: include/CL/cl.h:558]` |
| `R8G8B8A8_UNORM` | 28 | `CL_RGBA` + `CL_UNORM_INT8` | `[SDK: shared/dxgiformat.h:41]` `[SDK: include/CL/cl.h:543、565]` |
| `R8G8B8A8_UNORM_SRGB` | 29 | `CL_sRGBA` | `[SDK: shared/dxgiformat.h:42]` `[SDK: include/CL/cl.h:557]` |
| `R10G10B10A2_UNORM` | 24 | `CL_RGBA` + `CL_UNORM_INT_101010` | `[SDK: shared/dxgiformat.h:37]` `[SDK: include/CL/cl.h:543、569]` |
| `R16G16B16A16_FLOAT` | 10 | `CL_RGBA` + `CL_HALF_FLOAT` | `[SDK: shared/dxgiformat.h:23]` `[SDK: include/CL/cl.h:543、576]` |
| `B5G6R5_UNORM` | 85 | `CL_RGB` + `CL_UNORM_SHORT_565` | `[SDK: shared/dxgiformat.h:98]` `[SDK: include/CL/cl.h:542、567]` |
| `B5G5R5A1_UNORM` | 86 | `CL_BGRA` + `CL_UNORM_SHORT_555` | `[SDK: shared/dxgiformat.h:99]` `[SDK: include/CL/cl.h:544、568]` |

## 二值信号量怎么落到计数值上

监视栅栏是 64 位单调计数器，OpenCL 的二值信号量只有两个状态：等待完成时信号量复位为未发信号，两次等待之间必须再有一次信号，信号与等待一一配对。`cl_khr_semaphore` 的规范原文本机没有，这一条按 Vulkan 规范的同一定义推断 `[推断]`："waiting for a binary semaphore also unsignals that semaphore when the wait completes" `[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:4559-4564]`；rusticl 的 `core/semaphore.rs` 也按等待复位实现。监视栅栏没有"复位"，D3D11 一侧的 `Wait` 也不改栅栏值。

等待在栅栏值不小于给的值时完成，信号把栅栏推到给的值。点的来源按信号量的来源分三种：

| 信号量 | 点的来源 | 依据 |
|---|---|---|
| 按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 导入的 | 应用在 `sema_payload_list` 里给每一次等待与信号的取值 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13904-13913]` |
| 本进程建的 | 驱动按自己的计数取：`next` 是下一次信号要推到的点，建时取 1，信号推到 `next` 后加一 | 见 `src/gallium/drivers/panfrost/pan_fence_sem.h` 的 `pan_fence_sem_signal_point`、`pan_fence_sem_next_after_signal`、`pan_fence_sem_wait_point` |
| 建来导出的 | 应用给了 `sema_payload_list` 时用表里的取值，行同上一条；表为 `NULL` 时按上一行的计数取 | 规范不要求这一种给取值，所以只在应用给了表时用 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13915-13920]`。对方的等待与信号不经过本进程，驱动自己的计数与对方按应用取值等、发的点对不上；一致性测试的两个导出用例也按取值等与发 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/extensions/cl_khr_external_semaphore_dx_fence/test_external_semaphore_dx_fence_export.cpp:72-91、172-197]` |

- 取值表与对象表一一对应。列表里混有要取值与不要取值的项时，`sema_payload_list` 要给全长，不要取值的项照规范忽略应用给的取值 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13915-13920]`。
- 没有项要取值时，`sema_payload_list` 可以给 `NULL`，给了一张表时表里的取值照规范忽略 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:14019-14021、14116-14119]`。
- 有项要取值而 `sema_payload_list` 为 `NULL` 时，`clEnqueueWaitSemaphoresKHR` 与 `clEnqueueSignalSemaphoresKHR` 返回 `CL_INVALID_VALUE`，并写一行原因：字段 `sema_payload_list`，取值是第一个要取值的项的序号 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13922-13925、14087-14089、14188-14190]`。
- 取值为 0：规范没有写（无参考）。本实现不排这一次 GPU 等待或信号。理由：panfrost 把 `value == 0` 当作"没有给值"，原样传下去会改用驱动自己的计数，与应用的取值对不上。
- 栅栏由两侧驱动的信号量（按句柄导入的、建来导出的）不按本进程的"已发信号"状态排队，等待与信号都直接落到栅栏上。对方的等待与信号不经过本进程：按本进程的状态排队时，等待一侧等不到对方推的栅栏值（本进程的状态不因对方而改变），信号一侧会把"本侧信号、对方等待、本侧再信号"的第二次信号扣在队列线程上 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13910-13913]`。

本进程建的信号量按 `{栅栏, next}` 记账，`next` 是本侧已知的下一次信号的点：

- 建：`next` 取初值加一，初值为 0 时即 1。
- 信号：先交出本上下文未提交的全部批次，再把栅栏推到 `next`，成功后 `next` 取这一点加一（`pan_fence_sem_next_after_signal`）。信号包直接排进上下文，不先交出批次时，信号排在这些批次前面，等待方会在它们执行之前放行；rusticl 在信号之前不冲刷，因此由驱动交出。GPU 信号与 CPU 信号用同一套原语，见 `src/panfrost/lib/kmod/pan_wddm_fence.h`。限制：对方先把栅栏推过 `next` 时，本侧这次的信号推到的点不大于当前值。系统接受这次信号，栅栏不变，这一次信号不改变任何一方的等待结果。
- 等待：等最近一次信号推到的点，即 `next - 1`；`next <= 1` 时等 `next`，即等第一次信号（`pan_fence_sem_wait_point`）。只有本进程建的信号量在 rusticl 的队列线程上有"先等信号量处于已发信号状态"这一层，因此执行等待时与它配对的那次信号已经由本进程排进 GPU，`next` 已越过它；栅栏由两侧驱动的没有这一层，等待直接落到栅栏上。`next` 不变。
- 建来导出的信号量在应用给了取值表时按应用给的取值等与发，`next` 不参与取点，也不因这些信号推进（`pan_context.c` 的 `panfrost_fence_server_signal` 只在调用方没给取值时推进 `next`）。这样的信号量此后按本进程的计数不再与对方的点对得上，等待与信号都要带取值。
- 等待之前先交出本上下文未提交的全部批次，与信号一侧对称。GPU 等待排进上下文后，VidSch 扣住本上下文此后的全部提交；留在上下文里的批次（图像拷贝、图像填充等经 blitter 的命令不在派发时冲刷）若在等待之后才交出，队列顺序上位于等待之前的命令也要等这个信号量。应用在主机上等这些命令、之后才让对方发信号时，两边互相等待。

本进程建的信号量若等 `next`，等的是下一轮未排入 GPU 的信号。GPU 等待排在上下文上，VidSch 扣住同一上下文后面的全部提交，而下一轮信号又依赖这些提交，于是死锁。CTS 的 `semaphores_reuse` 就是这一序列：信号、等待、依赖等待的内核、主机等这次等待完成、依赖内核的下一轮信号。只发一次信号再等待的用例（`semaphores_simple_1`）后面没有作业，这个错误不会表现为挂住。取点写在 `src/gallium/drivers/panfrost/pan_fence_sem.h`，`pan_context.c` 的 `fence_server_signal` 与 `fence_server_sync` 调用它。

两种信号量共用的失败处理：

- 设备丢失：排等待之前读一次栅栏当前值，读到 TDR 饱和值 `UINT64_MAX` 时不排等待（排进去会当场满足，后面的作业读到对方没写完的数据），也不交出本上下文未提交的批次（等待不排进，没有要排在它之前的命令），记上下文失败。排等待失败时同样记上下文失败。两种情形下本进程建的信号量的 `next` 都不推进。记过失败之后本上下文交出的快照带 `error`，rusticl 的事件报 `CL_OUT_OF_RESOURCES`。导入之后对方才被 TDR 饱和、而本侧的等待已经排进 GPU 的，等待当场满足，这一次读不出丢失，由之后的提交或等待报出。
- GPU 信号失败（组已失去硬件队列、系统按已排队值拒绝回 0xC000000D 等）：CPU 先等本上下文已交出的作业做完（最多 5 秒），再用 CPU 信号把栅栏推到这一点，并记上下文失败。等待超时说明作业被一个不会到点的等待扣住：先销毁本上下文的组，再推本上下文栅栏与这个栅栏，置复位状态并重建上下文；规则见 [Flush 与等待的设计](../../../d3d-umd/gallium/flush-wait/design.md) 的"提交成功而 GPU 信号失败"一节。销毁组走 `D3DKMTDestroyContext`：dxgkrnl 先等这个上下文已交出的作业做完，再调内核驱动发 TERMINATE，组停下之后才推栅栏，因此推栅栏不会把仍在执行的作业用的 BO 交出去。限制：作业被一个永不满足的 GPU 等待（由 dxgkrnl 调度器持有）扣住时，`D3DKMTDestroyContext` 是作废这些等待后返回，还是一直等它们，尚未在板上验证。运行时的 `pfnDestroyContextCb` 文档写明销毁要等排着的工作做完才返回，见[等待永不满足时释放队列与上下文](#等待永不满足时释放队列与上下文)；若是一直等，调用线程会停在销毁组这一步，等这个点的一方（另一条 OpenCL 队列、另一个进程、D3D11 一侧的 `Wait`）也随之一直等 `[推断]`。`D3DKMTDestroyContext` 返回时，等这个点的一方不再挂住，本侧的事件报失败。CPU 信号也失败时等待方仍等不到，日志写出两次的返回码；这时本进程建的信号量的 `next` 不推进。
- 上面几种失败各写一行原因（栅栏句柄、点、当前值、返回码），同一原因只写第一次，之后计数，次数到 2 的幂时写一行累计次数。判定写在 `src/gallium/drivers/panfrost/pan_sync_account.h`。

应用须给出正确的取值：本实现按应用给的值排等待与信号，不核对它与对方推到的点是否一致；取值不正确时，等待可能当场满足，也可能永远等不到 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13910-13913]`。规范把"同一个二值信号量连等两次而中间没有信号"与"连发两次信号而中间没有等待"定为未定义行为 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:14054-14055、14155-14156]`，本实现不另加判定。

## 等待之后的 CPU 路径命令怎样排序

`clEnqueueWaitSemaphoresKHR` 之后入队的命令要等等待满足才开始，等待与信号的顺序语义由应用给的取值表达 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13910-13913]`。排进上下文的 GPU 等待由调度器扣住这个上下文后面的提交；有四类命令不产生 GPU 作业、由 CPU 直接读写内存，不经过排着的等待：

- `clEnqueueFillBuffer`：rusticl 的 fill 调 `ctx.clear_buffer`（`core/memory.rs`），panfrost 的 `clear_buffer` 接的是 `u_default_clear_buffer`（`pan_resource.c`），它经 `buffer_map` 的 `PIPE_MAP_WRITE | PIPE_MAP_DISCARD_WHOLE_RESOURCE` 由 CPU 写。
- `clEnqueueReadBuffer`、`clEnqueueWriteBuffer`：读回与 `u_default_buffer_subdata` 同样走 `buffer_map`。
- `clEnqueueMapBuffer`、`clEnqueueMapImage`：应用线程只分配主机侧的影子内存，`sync_map` 在命令闭包里才调 `ctx.buffer_map`（`core/memory.rs`）。

这些命令的完成由事件的栅栏表示，栅栏取上下文点的快照，早已到达，事件当场完成。开发板实测（`extsema` 第四遍）：等 5 之后的填充在 D3D11 信号 5 之前 300 ms 就报完成。CTS 的 `external_semaphores_reuse` 判的同样是等待之后的作业。

做法是在 panfrost 的映射入口补等，不改 rusticl：

- 上下文记一张"未到点的服务器等待"表（`pan_server_wait.h`，容量 8，纯逻辑表）。`fence_server_sync` 把等待排进 GPU 时把（同步对象句柄， 点）入表并为快照加一个引用（`pan_fence.c` 的 `panfrost_server_wait_record`）；同一栅栏只留最大的点。表满时先在 CPU 上等已记的各项（上限 5 秒，与 GPU 信号失败的 CPU 补救同一时限），清表放引用之后再加入，写一行原因（限次）；GPU 等待仍排在上下文上，清表不撤它。
- 映射入口（`pan_resource.c` 的 `panfrost_ptr_map`）在建 transfer 之前：先读各项当前值，去掉已到点的项并放掉引用；表空或应用声明不同步（`PIPE_MAP_UNSYNCHRONIZED`）时照旧往下；`PIPE_MAP_DONTBLOCK` 的映射还有未到点的项时回 `NULL`，与 GPU 占用的 `panfrost_map_would_block` 同一语义；其余在 CPU 上等全部项（无限，`pan_wddm_fence.h` 的 `wait_from_cpu`），等完清表放引用再映射。
- 读到 TDR 饱和值（设备已丢）的项按已到点去掉，映射按失败返回，与 CPU 等待回 `-ENODEV` 走同一分支（`pan_resource_map_fail.h` 的 `PAN_MAP_FAIL_SERVER_WAIT`）。原因行写资源、剩下的点数、第一个未到的句柄与点、读到的值，同一原因只写第一次。
- 表只在本上下文的线程上读写，不加锁：rusticl 每条命令队列一个上下文，`fence_server_sync` 与命令执行里的映射都在该队列的线程上（`mesa/pipe/fence.rs` 的 `gpu_wait_point`、`core/memory.rs` 的 `sync_map`）。D3D 前端不调 `fence_server_sync`（见 [Flush 与等待的设计](../../../d3d-umd/gallium/flush-wait/design.md) 的"跨进程同步的等待与信号"一节），D3D 上下文的表恒空，映射只多一次表空判断，不读栅栏。

为什么不在 rusticl 里等：每条命令前在队列线程上 CPU 等待，会让"等待永不满足时释放也要返回"的用法（销毁挂着等待的信号量与队列）挂住命令线程；回移上游的内置内核填充只修填充一类，读、写与映射仍不等。映射入口一处覆盖四类。单测见 [testing.md](testing.md) 的"主机单测"一节。

## 等待永不满足时释放队列与上下文

队列上排了一次 `clEnqueueWaitSemaphoresKHR`，它等的外部信号量永远不发信号（例如导出句柄的对端进程不发信号）。这时应用依次释放程序、内核、缓冲、队列、信号量与上下文，各个释放调用都返回 `CL_SUCCESS`，但这条队列的工作线程与信号线程不退出，队列的 D3DKMT 上下文也不销毁。开发板实测：释放之后 120 秒，建队列之后才出现的线程仍在。这是符合规范的行为，不是缺陷，原因与依据如下。

两个线程停在下面几处无限等待。由于没有现场栈，停的位置是按代码推出的 `[推断]`：

1. 工作线程。释放队列之后，队列的命令通道关闭，工作线程退出命令循环，放下队列的 pipe 上下文：`SendableQueueContext::drop` → `Device::recycle_context`（关闭上下文复用时直接放下）→ `PipeContext::drop`（`core/queue.rs`、`core/device.rs`）。`PipeContext::drop` 第一步是 `self.flush().wait()` `[参考: src/gallium/frontends/rusticl/mesa/pipe/context.rs:702-708]`，`fence_finish` 用的时限是 `OS_TIMEOUT_INFINITE` `[参考: src/gallium/frontends/rusticl/mesa/pipe/screen.rs:644-651]`。等的点是排在 GPU 等待之后那批作业的信号点，那批作业被调度器扣住，这个点永远到不了。panfrost 的 CPU 等待（`pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_cpu`）分段等待，只在设备移除时提前返回。
2. 即使越过第 1 处，`panfrost_destroy` 调用的 `csf_cleanup_context`（`pan_csf.c`）还要等本上下文最后一次提交的点。上下文没有记过提交失败时，这次等待没有时限。
3. 再往后是销毁组（`D3DKMTDestroyContext`）。运行时的 `pfnDestroyContextCb` 文档写明：上下文还有排着的工作没有做完时，销毁要等这些工作做完才返回，"blocks until the context finishes its work and then returns" `[参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dumddi\nc-d3dumddi-pfnd3dddi_destroycontextcb.md:69]`（该仓库为稀疏检出，这个文件取自 git `HEAD`）。`D3DKMTDestroyContext` 自身的文档没有写排着的工作怎样处理，查不到；内核一侧 `DxgkDdiDestroyContext` 的文档只要求驱动放掉为上下文分配的资源，也查不到。按运行时文档推断，`D3DKMTDestroyContext` 同样会等被扣住的提交 `[推断]`。因此驱动不能靠销毁组丢弃这些提交。
4. 信号线程。队列冲刷时把这批作业的栅栏快照交给信号线程，信号线程用 `fence.wait()` 等这个快照（`core/queue.rs` 的信号线程），同样等不到。

拆除路径不经过映射入口（`panfrost_ptr_map`）。上一节"等待之后的 CPU 路径命令怎样排序"里的无限 CPU 等待，只在命令执行中的映射上发生 `[推断]`。

规范的要求：

- `clReleaseCommandQueue`：引用计数归零，并且队列上排的命令都已完成之后，队列才删除 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:361-363]`。
- `clReleaseSemaphoreKHR`：引用计数归零，并且用到这个信号量的命令都已完成之后，信号量才删除 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:14231-14233]`。
- `clReleaseContext`：上下文删除时，未完成的命令"可以"异常终止（may be abnormally terminated），规范没有要求必须终止 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3744-3749]`。rusticl 里事件持有上下文的引用（`core/event.rs` 的 `Event::context`），未完成的事件由信号线程持有，因此上下文在命令完成之前不会删除，这一条走不到。
- 对等待一个永远不会完成的用户事件的情形，规范的说明是：等待的命令会一直等，相关的事件、内存对象、命令队列与上下文"likely to leak"，顺序队列"may cease to do any work" `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13099-13115]`。外部信号量永不发信号与这种情形相同。
- `cl_khr_semaphore` 与 `cl_khr_external_semaphore` 两份扩展文档里，关于等待永不满足的说法查不到。

上游 Linux 路径同样会一直等：`csf_cleanup_context` 的非 Windows 分支用 `drmSyncobjWait(..., INT64_MAX, ...)` 等上下文栅栏，`PipeContext::drop` 的 `flush().wait()` 也是上游原样。

对端随后发信号时，被扣住的作业执行，各处等待到点，两个线程都会退出，D3DKMT 上下文随之销毁 `[推断]`。

本模块的验证按上面两点分开：对端不发信号时，释放之后队列线程仍在不算失败；对端随后发信号，队列的两个线程要在 10 秒内退出。验证程序是 `clprobe -destroyhang`，判据见 [clprobe › destroyhang](../../opencl-testing/clprobe/testing.md#destroyhang)。

## 信号量的同步对象什么时候关

- 按 NT 句柄导入时，驱动在 `create_fence_win32` 调用期间用应用的 NT 句柄打开本进程的同步对象（`D3DKMTOpenSyncObjectFromNtHandle2`），调用返回后不再用、也不关应用的句柄。NT 句柄的所有权不随导入转移，由应用自己 `CloseHandle`，与外部内存的导入相同 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13961-13998]` `[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:5034-5038]`。
- 建出的信号量与按 NT 句柄导入的信号量各有一个本地句柄，只属于这一份 `pipe_fence`。最后一个引用放掉时关掉句柄（`D3DKMTDestroySynchronizationObject`）。导入的句柄只是本进程的一次打开，关掉它不影响对方（D3D11 或另一个 OpenCL 进程）仍持有的同步对象；建出的信号量导出过 NT 句柄时，同步对象活到那个 NT 句柄也被关掉 `[推断]`。
- 导入交出的 `pipe_fence` 只有一个引用，归调用方：rusticl 的 `create_fence_win32`（`mesa/pipe/screen.rs`）传入空指针、只持一份、释放时只减一次。传入的指针非空时按 `p_screen.h` 的约定先放掉旧的那一份。
- 导入时栅栏读到 TDR 饱和值而拒绝导入时，已打开的本地句柄当场关掉。
- `fence_server_sync` 与 `fence_server_signal` 把等待或信号排进上下文之后，上下文另持这份 `pipe_fence` 的一个引用，到上下文栅栏越过下一次提交的点（或上下文销毁）才放。rusticl 的命令执行完这两个调用就放掉信号量，GPU 此时可能尚未执行这项操作；关句柄时仍排着的等待与信号由图形内核怎样处理，SDK 头与文档都没有写明 `[推断]`。规则见 [Flush 与等待的设计](../../../d3d-umd/gallium/flush-wait/design.md) 的"栅栏为什么是快照"一节，判定写在 `src/gallium/drivers/panfrost/pan_fence_life.h`。
- 因此一条队列排过信号量的等待或信号之后若不再提交作业，这些信号量的句柄要到队列（上下文）销毁时才关。

## 导出要建栅栏时带什么

`clGetSemaphoreHandleForTypeKHR` 要给出 NT 句柄，建栅栏时就得按"可导出"建：

1. `D3DDDI_SYNCHRONIZATIONOBJECTINFO2.Info.Flags` 的 `Shared` 与 `NtSecuritySharing` 两位都置 1，连同既有的 `NoGPUAccess` 即 `Flags` 0x83 `[SDK: shared/d3dukmdt.h:1762-1763]`。`NtSecuritySharing` 只在 `Shared` 置位时有效：只置 `NtSecuritySharing`（0x82）时图形内核回 0xC000000D，电脑与开发板实测相同，见 [dxgkrnl 的监视栅栏规则](../../../umd-common/kmod-win/sync/platform.md)。
2. 建好后用 `D3DKMTShareObjects` 出 NT 句柄，`dwDesiredAccess` 用读写全权 `[SDK: shared/d3dkmthk.h:5890-5896、1749-1750]`。
3. 既有的建法是 `NoGPUAccess = 1` 且不共享，它的填法被 Vulkan 驱动与主机单测逐字核对，不能加参数，见 `src/panfrost/lib/kmod/pan_wddm_fence.c`。做法是可共享的建法另开一个原语 `pan_wddm_fence_create_shared`（与既有建法同填法，另置 `Shared` 与 `NtSecuritySharing` 两位），打开与导出也各是一个原语。
4. 导入一侧用二版打开结构，拿回 CPU 映射读当前值 `[SDK: shared/d3dkmthk.h:1695-1715]`。读到的值用于判 TDR 饱和值，并加一作为导入信号量的 `next`（`pan_fence.c` 的 `panfrost_create_fence_win32`）。按这一种句柄导入的信号量，等待与信号的点由应用给。调用方给了取值时用取值；没给取值时按 `next` 取点，与本进程建的信号量同一份规则（`pan_fence_sem.h`：信号推到 `next`，等待等 `next - 1`，`next <= 1` 时等 `next`）。

报 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059），不报 `cl_khr_external_semaphore_win32` 的三种不透明句柄。规范把 `ID3D12Device::CreateSharedHandle` 与 `ID3D11Fence::CreateSharedHandle` 给出的句柄都归在 `D3D12_FENCE` 这一种下，并要求这一种由应用给取值 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13904-13913]`。不透明句柄不能表达栅栏的取值 `[推断]`：规范只说这种句柄"在 OpenCL 与兼容 API 之外用处有限" `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13936-13937]`，D3D 的栅栏接口没有按它打开的路。在时间线上模拟二值同步对象又要另记下一个点，上游写明这种模拟不能支持任何共享接口 `[参考: src/vulkan/runtime/vk_sync_binary.h:40-46]`。外部内存的 `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` 不受影响。

## 驱动 UUID 的取法

- 两侧同一串、同一取法，实现只有一份：`src/panfrost/lib/pan_driver_uuid.h` 的 `pan_driver_uuid`。OpenCL 一侧（`src/gallium/drivers/panfrost/pan_screen.c` 的 `panfrost_get_driver_uuid`，rusticl 原样报成 `CL_DRIVER_UUID_KHR`）与本项目 Vulkan 驱动一侧（`src/panfrost/vulkan/panvk_vX_physical_device.c` 填的 `properties->driverUUID`）都调它。
- 串只有两段，直接相接：`PACKAGE_VERSION` 与 `MESA_GIT_SHA1`。后者由 `bin/git_sha1_gen.py` 生成为 `" (git-<10 位提交号>)"`，取不到提交号时是空串 `[参考: bin/git_sha1_gen.py:46-50]`。串里不含编译时刻、构建目录、驱动文件名，也不含 Vulkan 一侧的着色器布局快照。
- 取法：串的字节取摘要，取前 16 字节。实现在头里用 `SHA1Init` / `SHA1Update` / `SHA1Final` 算出，这三个函数在本版 mesa 里算的是 BLAKE3，共 32 字节，名字仍叫 sha1 是历史原因 `[参考: src/util/sha1/sha1.h:17]`。因此这个值不等于外部工具计算的 SHA-1。用途不受影响：驱动 UUID 只要求同一棵树计算同一个值、源码变了才变，不要求与外部工具一致。
- 好处：同一棵树编出的三种架构 DLL 报同一个值；两个 DLL（OpenCL 与 Vulkan）报同一个值；源码变了值就变；重编同一个提交不改值。
- 不动三样东西：`pipelineCacheUUID`、`shaderBinaryUUID` 与 `optimalTilingLayoutUUID` 仍由 `instance->driver_build_sha` 派生（`src/panfrost/vulkan/panvk_instance.c` 的 `panvk_CreateInstance` 用 `PANVK_WIN_BUILD_ID_SEED` 与五个架构的着色器布局快照算），它们要跟着着色器序列化布局与格式版本走，与驱动 UUID 无关。`driverUUID` 的取法换了之后这三项逐字节不变。


## 测试程序一侧怎么建共享栅栏

`clinterop` 的 `extsema` 用 D3D11 的栅栏，不用 `D3DKMT` 直接建：

1. `ID3D11Device5::CreateFence(0, D3D11_FENCE_FLAG_SHARED, ...)` 建栅栏：导出句柄要求建时带这个标志 `[SDK: um/d3d11_4.h:1037]`。
2. `ID3D11Fence::CreateSharedHandle(NULL, GENERIC_ALL, NULL, &h)` 取 NT 句柄 `[SDK: um/d3d11_3.h:4316]`。
3. CL 一侧用 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）导入这个句柄 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13904-13907]`。设备不报 `cl_khr_external_semaphore_dx_fence`、或导入句柄类型表里没有这一项时，这一项记 `SKIP` 并写原因。
4. 四遍的等待与信号都给取值，依次为 1～5：CL 信号 1，D3D11 `ID3D11DeviceContext4::Wait(fence, 1)` 之后用 `GetCompletedValue` 轮询；D3D11 `Signal(fence, 2)`，CL 等 2；CL 等过之后信号 3，D3D11 `Wait(fence, 3)`；D3D11 连发 4、5，CL 连等 4、5，第二次等待之后的填充作业在 D3D11 发 5 之前不能完成 `[SDK: um/d3d11_3.h:5813-5826、4319]`。
5. 最后一步交 `NULL` 取值表：`clEnqueueWaitSemaphoresKHR` 与 `clEnqueueSignalSemaphoresKHR` 都返回 `CL_INVALID_VALUE` `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13922-13925、14087-14089]`。

选 D3D11 栅栏而不用 `D3DKMT` 直接建的理由：测试程序只需要 COM 接口，与它已有的 D3D11 设备共用适配器，不引 `d3dkmthk.h`。代价是要求设备是 5 代，取不到时这一项记 `SKIP`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只报 NT 句柄 | 与 D3D11 一侧的共享资源同一种句柄；能做访问权限 | 同时报 NT 与全局句柄 | `[SDK: include/CL/cl_ext.h:1989-1990]` |
| 图像只按线性导入 | 建侧只给出线性布局，按线性报就不用应用带行距 | 支持带行距的导入 | 见 `src/panfrost/vulkan/panvk_ext_mem_win32.h` |
| 本进程建的信号量由驱动按自己的计数取点 | 等待与信号都由本进程排，应用不给取值；用点号表达"下一次信号"最直接 | 用 0 与 1 两个固定值 | 见 `src/gallium/drivers/panfrost/pan_fence_sem.h`，单测 `pan_fence_sem` |
| 建来导出的信号量有取值表时用应用给的点 | 栅栏交给对方之后，对方按应用给的值等与发；驱动自己的计数与那些值对不上，信号放不开对方排着的等待 | 一律按本进程的计数取 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13915-13920]`，单测 `rusticl_ext_mem_win32` 的 `rusticl_ext_mem_win32_semaphore_payload_is_point` |
| 按 D3D12 栅栏导入的信号量由应用给点 | 规范要求这一种给取值；对方（D3D11 或另一个进程）的等待与信号不经过本进程，本进程无法推断对方推到哪一点 | 按本进程的信号次数推算 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13904-13913]` |
| 本进程建的信号量等最近一次信号的点 | rusticl 保证等待执行时配对的信号已排进 GPU；等下一个点会扣住同一上下文后面的作业而死锁。栅栏由两侧驱动的没有这一层，等待直接落到栅栏上 | 一律等 `next` | 见 `src/gallium/frontends/rusticl/core/semaphore.rs` 的 `SemaphoreState::do_action` |
| 排进 GPU 的等待与信号由上下文持住信号量，到下一次提交的点才关句柄 | 关句柄时仍排着的操作怎样处理没有出处，等到点不依赖这一点 | 引用归零立即关句柄 | `[推断]`，单测 `pan_fence_life` |
| 只报 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` | 规范把 D3D11 与 D3D12 栅栏的共享句柄都归这一种；取值由应用给，两侧对得上 | 报不透明句柄 `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR` | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13904-13913]` |
| 不报 `cl_khr_external_semaphore_win32` | 不透明句柄不能表达栅栏的取值 `[推断]`：规范只说它在 OpenCL 与兼容 API 之外用处有限；时间线上模拟二值同步对象不能支持共享接口 | 报着，只用于本进程 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13936-13937]` `[参考: src/vulkan/runtime/vk_sync_binary.h:40-46]` |
| 驱动 UUID 用版本与提交号算，两侧同一份实现 | 同一棵树的三档 DLL 值相同，OpenCL 与 Vulkan 两个 DLL 也相同；源码变才变，不含编译时刻 | 两侧各按自己的构建编号算（Vulkan 一侧原取 `driver_build_sha` 的前 16 字节） | 见 `src/panfrost/lib/pan_driver_uuid.h`、`src/panfrost/vulkan/panvk_vX_physical_device.c` |
| 测试程序用 D3D11 栅栏建共享栅栏 | 只依赖 COM，与测试程序已有的 D3D11 设备同适配器 | 测试程序直接调 `D3DKMT` 建监视栅栏 | `[SDK: um/d3d11_4.h:1037]` |

## 已知限制

- 缓冲没有可用的来源：本项目的 D3D 用户态驱动不共享缓冲，见 `src/gallium/frontends/d3d10umd/Resource.cpp`。D3D11 一侧的缓冲导入因此只在电脑上验证；开发板上的缓冲导入来自本项目的 Vulkan 驱动导出的分配（见"头部无效、描述块带 VK_EXPORT 的分配"一节）。
- 与本项目 Vulkan 驱动之间的导入只覆盖单平面：两平面视频布局（`PAN_WDDM_SHARED_LAYOUT_VIDEO_LINEAR`）、布局类别 4（`PAN_WDDM_SHARED_LAYOUT_D3D12_REBUILD`）、可共享布局表外的修饰符、一维与三维纹理与多重采样图像都拒，见同一节。Vulkan 一侧给缓冲与最优布局的二维图像（修饰符是 16x16 交错或 AFBC 0x51）写的描述块都能导入。
- OpenCL 一侧的入口仍只收单级单层的二维图像与缓冲：`image_desc.num_mip_levels > 1` 与 `image_array_size > 1` 在 `src/gallium/frontends/rusticl/core/memory.rs` 就被拒，多级 mip 与多层只在驱动这一层收得住，判据里按「导入被拒」判过（`clinterop` 的 `vkexport`），见 [README › 限制](README.md#限制)。
- 驱动 UUID 两侧相同（版本号与提交号取摘要的前 16 字节），见[驱动 UUID 的取法](#驱动%20UUID%20的取法)。
- `cl_khr_external_memory_dma_buf`、`_opaque_fd`、`_sync_fd` 这几项在本项目不报：Windows 上 fd 方式的导入一律拒绝，理由与 Vulkan 驱动相同，见[显存与地址映射](../../../vulkan/device-memory/memory/README.md)。
- 信号量不收不透明句柄：`CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR` 与它的两个变体在导入与导出时都返回 `CL_INVALID_PROPERTY`。导入时原因行写 `handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR, import with that handle type`，导出声明时写 `handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`。不透明句柄不能表达栅栏的取值 `[推断]`，见[导出要建栅栏时带什么](#导出要建栅栏时带什么)。

## D3D9 适配器 LUID 的两支取法

`cl_khr_dx9_media_sharing` 的适配器 LUID 有两条取法，本机实测结果如下（Windows，NVIDIA RTX 4070 SUPER 与 Intel UHD 770 的机器，隐藏窗口上的设备）：

- `Direct3DCreate9` 得到的 `IDirect3D9` 对 `IID_IDirect3D9Ex` 回 `E_NOINTERFACE`（0x80004002）。非 Ex 设备的 `GetDirect3D` 返回同一个对象，对该 IID 也回这个码。`Direct3DCreate9Ex` 的对象回 `S_OK`。
- 因此非 Ex 设备只能走第二支：`GetCreationParameters` 的 `AdapterOrdinal` → `GetAdapterIdentifier` 的 `DeviceName` → `D3DKMTOpenAdapterFromGdiDisplayName` → `D3DKMTCloseAdapter`。
- `D3DADAPTER_IDENTIFIER9::DeviceName` 是 `char[32]` 的 ANSI 名字（`\\.\DISPLAY1`），`D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME::DeviceName` 是 `WCHAR[32]`。直接复制字符串得到的是字符间距为 0 的名字，函数回 `STATUS_UNSUCCESSFUL`；转成宽字符后回 `STATUS_SUCCESS`。
- 两支取到的 LUID 相同：Ex 设备的 `GetAdapterLUID` 与本机 `\\.\DISPLAY1` 的 KMT 一支都给出 `00000000:000126c9`，与 DXGI 0 号适配器一致。
- DXGI 的适配器表里有三块同名的 RTX 4070 SUPER，LUID 分别为 `00000000:000126c9`、`00000000:000208cc`、`00000000:0002048d`；匹配因此只按 LUID，不按名称。

依据：`[参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3d9ex-getadapterluid.md:58-74]`、`[参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9-idirect3ddevice9-getdirect3d.md:52-62]`；结构、函数原型与 `NTSTATUS` 的来源见 `[SDK: shared\d3dkmthk.h:2492-2498、2569-2572、5934-5936]` 与 `[SDK: um\winternl.h:51 的 NTSTATUS]`。
