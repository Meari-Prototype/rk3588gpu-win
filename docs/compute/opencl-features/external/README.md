---
id: CMP-FEAT-EXTM
title: 外部内存与同步
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_shared_desc.h
  - mesa:src/panfrost/lib/pan_wddm_shared_layout.h
  - mesa:src/panfrost/lib/pan_driver_uuid.h
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_fence.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/gallium/frontends/rusticl/rusticl_ext_mem_win32.h
  - mesa:src/gallium/frontends/rusticl/rusticl_ext_mem_win32_test.c
  - mesa:src/gallium/frontends/rusticl/api/memory.rs
  - mesa:src/gallium/frontends/rusticl/api/semaphore.rs
---
# 外部内存与同步

让 OpenCL 与 Vulkan 互操作：外部内存对象与信号量按共享句柄在两侧之间传递。

## 职责

- 负责：与 Vulkan 互操作的外部内存与信号量，即 rusticl 已导出入口的 `cl_khr_external_memory` 与 `cl_khr_external_semaphore` 两组扩展。
- 负责：按 NT 句柄把 D3D11 建的共享分配导入成 gallium panfrost 的缓冲或线性二维纹理，并判定收什么、拒什么。
- 不负责：Vulkan 侧的显存分配、按 NT 句柄导入资源的校验与拒绝原因，归 [显存与地址映射](../../../vulkan/device-memory/memory/README.md)（`VK-DEV-MEM`）。
- 不负责：GL 共享，Windows 上不启用，见 [POSIX 收口](../../rusticl-win/posix/README.md)（`CMP-RCL-POSIX`）。
- 依赖：`CMP-RCL`。rusticl 要先能建上下文与内存对象，外部内存才有落脚处。
- 依赖：`VK-DEV-MEM`。Vulkan 侧只能按 NT 句柄导入 D3D11 共享纹理，fd 方式一律拒绝，OpenCL 这一侧的可传句柄以这条为准。
- 依赖：GPU 内核驱动。按 NT 句柄打开分配的动作由 WDDM 后端完成。入口与两级的核对规则在 `src/panfrost/lib/kmod/pan_wddm_xport.h` 与 `src/panfrost/lib/kmod/pan_wddm_kmod.c`，规则的说明见 [显存与地址映射](../../../vulkan/device-memory/memory/README.md)。

## 导入路径

只有共享分配进得来：应用先从共享分配取 NT 句柄，再把句柄交进来。没建共享分配的资源取不到 NT 句柄，本实现没有第二条入口，见 `src/gallium/frontends/d3d10umd/Resource.cpp`。

从一段 NT 句柄到可用的 gallium 资源要过四步。前三步与本项目 Vulkan 驱动导入 D3D11 共享纹理完全一样，第四步落到 gallium 的对象上。

| 步 | 做什么 | 位置 |
|---|---|---|
| 1 | 应用给出 NT 句柄（D3D11 一侧由 `IDXGIResource1::CreateSharedHandle` 取） | 见 [D3D11 互操作的设计](../d3d11-sharing/design.md) |
| 2 | 按 NT 句柄打开分配：查询长度、打开、核对两级私有数据、导入成不拥有的 BO | `pan_wddm_kmod_bo_import_shared_nt_handle`（`src/panfrost/lib/kmod/pan_wddm_xport.h`），核对规则见 [显存与地址映射](../../../vulkan/device-memory/memory/README.md) |
| 3 | 把 BO 挂到 gallium 层：按句柄去重、分配槽号、映射 GPU 地址、置 `PAN_BO_SHARED` | `panfrost_bo_import_shared_nt`（`src/gallium/drivers/panfrost/pan_bo.c`） |
| 4 | 按导入侧核过的表面描述建资源：缓冲按对象大小，二维纹理按行距 | `panfrost_resource_from_handle`（`src/gallium/drivers/panfrost/pan_resource.c`） |

`panfrost_resource_from_handle` 收的句柄类型是 `WINSYS_HANDLE_TYPE_WIN32_HANDLE`。Windows 上这个类型与 `WINSYS_HANDLE_TYPE_FD` 同号 `[参考: src/gallium/include/frontend/winsys_handle.h:15-17]`。因此同一个编号进去只走 NT 句柄这一条路。

打开回来之后按资源级私有数据分三路（依据是 kmod 打开的结果，不看调用方传来的修饰符）：

| 路 | 什么时候走 | 布局来源 | 判定与原因行 |
|---|---|---|---|
| 有表面描述 | 头部有效（`pan_wddm_shared_import.head_valid`） | 私有数据的 `RKG_SURF_PRIV` | 本文[收与不收](#收与不收) |
| 描述块还原 | 头部无效，资源级私有数据里带本驱动（Vulkan 一侧）导出的描述块，`flags` 带 `VK_EXPORT` | 描述块记的资源与布局 | `pan_resource_ext_mem_win32_plan_vk_export` 等纯函数，见[描述块还原路](#描述块还原路) |
| 按句柄算布局 | 头部无效，没有本驱动导出的描述块（GL 互操作导出的分配；D3D11 建的共享纹理只有 56 字节头部） | `winsys_handle` 的行距、偏移、修饰符与模板 | `pan_resource_ext_mem_win32_check_gl_*` 一组，见[设计 › 没有表面描述的分配](design.md#没有表面描述的分配) |

两张资源的布局细节：

- 缓冲：对象大小就是 `pipe_resource` 的宽度，行距交给线性布局按宽度自己算，不看导入侧的行距与格式。描述块还原路另核宽度不超过描述块记的 `buffer_byte_size`（32 位的 `width` 装不下 4 GiB 以上的缓冲）。
- 二维纹理（头部一路）：行距取导入侧私有数据里的 `RKG_SURF_PRIV.Pitch`，不按宽度重算。理由与 Vulkan 驱动导入交换链纹理相同：布局是 D3D 一侧建的，重算会与真实布局不符，见 `src/panfrost/vulkan/panvk_ext_mem_win32.h`。
- 头部一路与按句柄算布局一路的 `modifier` 都取 `DRM_FORMAT_MOD_LINEAR`；描述块还原路用描述块记的修饰符（线性、16x16 交错或 AFBC 0x51）。

缓冲只比大小：对象大小不超过共享分配的容量就能创建资源，不要求分配来自 D3D 缓冲。D3D 一侧不共享缓冲，`clinterop` 的 `extmem` 项就把共享纹理的分配当缓冲导入，用例见 [测试 › 每项的判据](testing.md#每项的判据)。

## 收与不收

下面这张表是头部有效（有表面描述）那一支的判定，也就是 D3D 用户态驱动建的共享纹理：判定写成只依赖标准头的纯函数，放在 `src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h`，主机单测直接包含它。判定顺序固定，先便宜的先判：

| 顺序 | 判什么 | 函数 | 拒绝时 |
|---|---|---|---|
| 1 | 句柄类型是 `WINSYS_HANDLE_TYPE_WIN32_HANDLE`，且句柄不为空 | `pan_resource_ext_mem_win32_check_handle_type`，由主机单测核对；驱动里由 `resource_from_handle` 开头的断言判类型，`pan_resource_ext_mem_win32_check_handle` 判空句柄 | 无法创建资源 |
| 2 | 资源目标是缓冲或二维纹理 | `pan_resource_ext_mem_win32_check_target` | 无法创建资源 |
| 3 | 单 mip、单 array 元素、无多重采样、单层 | `pan_resource_ext_mem_win32_check_layers` | 无法创建资源 |
| 4 | 打开分配，拿回核对过的表面描述 | `panfrost_bo_import_shared_nt`，见本文[导入路径](#导入路径)的步 2 与步 3 | 无法创建资源，原因行由 kmod 写出 |
| 5 | 二维纹理的格式在线性可用表里，行距是 64 字节的整数倍且装得下一行像素 | `pan_resource_ext_mem_win32_check_texture` | 无法创建资源 |
| 6 | 二维纹理的应用宽高与导入侧表面描述一致 | `pan_resource_ext_mem_win32_check_extent` | 无法创建资源 |
| 7 | 对象大小不超过共享分配的容量，缓冲与二维纹理都判 | `pan_resource_ext_mem_win32_check_size` | 无法创建资源 |

- 第一步的类型在驱动里不逐个比：`resource_from_handle` 开头用断言限定 Windows 上只放行 `WINSYS_HANDLE_TYPE_WIN32_HANDLE` 与 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION`，后者是 D3D 用户态驱动在同一设备内用的类型，见 `src/gallium/drivers/panfrost/pan_resource.c`。纯函数 `pan_resource_ext_mem_win32_check_handle_type` 只被主机单测调用，用来固定"只认 NT 句柄"这条取值。
- 句柄为空在第 3 步之后判，原因文字是 `handle is null`，与 rusticl 一侧同一原因的文字相同。

线性可用表共 8 种 DXGI 格式，取自本项目 Vulkan 驱动的导入表：`B8G8R8A8_UNORM`（87）、`B8G8R8A8_UNORM_SRGB`（91）、`R8G8B8A8_UNORM`（28）、`R8G8B8A8_UNORM_SRGB`（29）、`R10G10B10A2_UNORM`（24）、`R16G16B16A16_FLOAT`（10）、`B5G6R5_UNORM`（85）、`B5G5R5A1_UNORM`（86），见 `src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h`。这 8 种不是 D3D 建侧的限制：建侧能共享的格式更多。表外的格式一律拒绝，即使 D3D 侧已经建成共享分配。

大小按页比，不按原始字节数比。共享分配的容量是建侧的请求字节数按 4 KiB 向上取整的结果，对象要的字节数不超过这个容量才算通过。开发板实测 1920×1061 的那一份：请求 8148480 字节，取整后 8151040 字节。

两种资源要的字节数不同：

- 二维纹理要的是行距 × 高，与建侧的请求字节数相同，取整后恒装得下。
- 缓冲要的是应用给的字节数。应用按整页的 8151040 字节导入同一份分配时，按原始字节数比会误拒，按取整后的容量比才通过；再多就要拒绝。

拒绝时驱动写一行原因。内容是对象名、句柄类型、`DXGI_FORMAT` 的取值、应用给的宽高、导入侧的宽高、行距、对象要的字节数与分配字节数，末尾是原因文字。同一个原因只写第一次，之后只计数，每 1000 次补一行计数，见 `src/gallium/drivers/panfrost/pan_resource.c`。驱动写出的样子如下，这一行是应用把开发板上那份 1920×1061 的分配当缓冲导入、要 8294400 字节（1920×1080×4）的情形：容量 8151040 字节装不下，按大小拒绝。`template` 一栏是应用给的对象描述，缓冲的宽度就是字节数，高是 1。

```
panfrost: shared handle import refused, object=resource_from_handle handle_type=WIN32_HANDLE dxgi_format=87 template=8294400x1 imported=1920x1061 pitch=7680 wanted=8294400 shared=8148480: size is larger than the shared allocation
```

### 描述块还原路

本项目的 Vulkan 驱动导出内存时写 56 字节头部加 152 字节描述块（`struct pan_wddm_shared_desc`，见 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h`）：除专用分配的线性二维图像外头部全 0，资源与布局全在描述块里，`flags` 带 `VK_EXPORT`。头部无效而描述块合格时按描述块还原，判定依次在三个纯函数里（`src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h`）：

| 顺序 | 判什么 | 函数 | 拒绝时 |
|---|---|---|---|
| 1 | 资源级私有数据够长、魔数是 `'D12S'`；没有描述块时回 `VK_NO_DESC`，照上一路走 | `pan_resource_ext_mem_win32_plan_vk_export` | 只有"有描述块但不合格"才算拒绝 |
| 2 | 描述块带 `VK_EXPORT`（不是本驱动写的不退回上一路，按拒绝处理） | 同上 | 无法创建资源，原因行写 `flags` 的取值 |
| 3 | 描述块逐字段核（不可信输入；布局类别 4 由它按专门原因拒绝） | `pan_wddm_shared_desc_check` | 原因行写它交回的字段名、原值与原因短语 |
| 4 | 带资源描述、资源是缓冲或二维纹理、布局类别在线性/16x16 交错/AFBC 0x51 三者之内、单平面、单采样 | `pan_resource_ext_mem_win32_plan_vk_export` | 无法创建资源 |
| 5 | 目标、级数、层数、采样数、宽高、格式块几何与模板一致 | `pan_resource_ext_mem_win32_check_vk_template` | 无法创建资源 |
| 6 | 缓冲的宽度不超过描述块记的字节数；图像的布局总长加起点不超过分配 | `pan_resource_ext_mem_win32_check_vk_size` | 无法创建资源 |
| 7 | 布局重算并与描述块逐值核对（行距、层距、平面 1 起点、总长） | `pan_wddm_shared_layout` 与 `pan_wddm_shared_layout_check` | 无法创建资源，原因行写第一处差异 |

- 收的形状：缓冲（真实字节数取 `buffer_byte_size`，可以超过 4 GiB）、二维图像（线性、16x16 交错、AFBC 0x51 三种布局，单平面，可以有多级 mip 与多层）。
- 仍拒的：布局类别 4（`PAN_WDDM_SHARED_LAYOUT_D3D12_REBUILD`，只由 D3D12 用户态驱动打开）、可共享布局表外的修饰符、两平面视频布局（视频按头部一路的平面导入）、一维与三维纹理、多重采样图像，以及目标、级数、层数、采样数、宽高或格式块几何与模板不同的模板。格式按块几何比，族内的 `UNORM` 与 `SRGB` 这类同布局写法算相容。
- 拒绝原因行是第三份（`pan_resource_ext_mem_win32_log_reject_vk`），写对象、句柄与句柄类型、模板与描述块两侧的取值、分配字节数，描述块核不过时另写字段名、原值与原因短语；同一原因只写第一次，之后每 1000 次补一行计数。样子见 [design.md › 头部无效、描述块带 VK_EXPORT 的分配](design.md#头部无效、描述块带%20VK_EXPORT%20的分配)。
- 打开分配的动作、两级私有数据的核对与 BO 的所有权与其它几路相同，见本文[导入路径](#导入路径)与[销毁](#销毁)。
- OpenCL 一侧的入口仍只收单 mip 的二维图像与缓冲（`src/gallium/frontends/rusticl/core/memory.rs` 在导入前拒 `image_desc.num_mip_levels > 1`），多级 mip 与多层只在驱动这一层收得住。

## 销毁

导入的 BO 不拥有底层分配。最后一处引用放掉时，驱动只关本进程这次打开得到的句柄，不关 D3D 一侧的分配，见 `src/panfrost/lib/kmod/pan_wddm_xport.h`。理由与 Vulkan 驱动相同：分配归建侧，导入方跟着释放会让未完成的访问落到已回收的分配上，见 `src/panfrost/lib/kmod/pan_wddm_kmod.c`。

同一进程里重复导入同一份分配时，kmod 与 gallium 两层都按句柄去重：只有一块 BO，多余打开的句柄立即关掉，引用计数照旧加减。

## 信号量

二值信号量的对象是一块可导出的监视栅栏。按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）导入的信号量，等待与信号的取值由应用给：等待在栅栏值不小于给的值时完成，信号把栅栏推到给的值。本进程建的信号量不要取值，驱动按自己的计数取点：每块栅栏另记 `next`，含义是"下一次信号要推到的点"，建时 `next` 取初值加一（初值 0，即 1）；信号先交出本上下文的批次，再把栅栏推到 `next`，成功后 `next` 取这一点加一；等待等最近一次信号的点，即 `next - 1`，`next <= 1` 时等 `next`。建来导出的信号量在应用给了取值表时用表里的取值当点：句柄交给对方之后，对方按应用给的值等与发。栅栏由两侧驱动的信号量的等待不按本进程的"已发信号"状态排队，直接等栅栏。CPU 与 GPU 的信号、等待都落在同一块栅栏上，落法见 [design.md › 二值信号量怎么落到计数值上](design.md#二值信号量怎么落到计数值上)。

报哪些，取决于屏的能力与回调：

| 扩展 | 报不报 | 条件 |
|---|---|---|
| `cl_khr_semaphore` 1.0.1 | 报 | 屏要同时有 `fence_signal` 能力与 `semaphore_create` 回调，本实现两个都有，见 `src/gallium/frontends/rusticl/core/device.rs` 与 `src/gallium/drivers/panfrost/pan_screen.c` |
| `cl_khr_external_semaphore` 1.0.1 | 报 | 屏要能按 NT 句柄进也出：`fence_signal` 能力与建、导入、导出三个回调都在，见 `src/gallium/frontends/rusticl/core/device.rs` 与 `src/gallium/drivers/panfrost/pan_fence.c` |
| `cl_khr_external_semaphore_dx_fence` 0.9.0 | 报 | 与上一项同条件。句柄类型表里只有 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 这一项，见 `src/gallium/frontends/rusticl/api/device.rs` 与 `api/platform.rs` |
| `cl_khr_external_semaphore_win32` | 不报 | 三种不透明句柄都不收：它们不能表达栅栏的取值，理由见下文句柄类型一条 |
| `cl_khr_external_semaphore_sync_fd` | 不报 | Windows 上没有 fd 那条路，报出来也导不进来，见 `src/gallium/frontends/rusticl/api/semaphore.rs` |

- 信号量类型只报 `CL_SEMAPHORE_TYPE_BINARY_KHR` 一种，见 `src/gallium/frontends/rusticl/api/device.rs`。
- 句柄类型：四张表（平台与设备的导入、导出各两张）都只有 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）一项。D3D11 与 D3D12 栅栏的共享句柄都归这一种，NT 句柄可以导入，也可以导出：导入走 `create_fence_win32`，导出走 `fence_get_win32_handle`，句柄指向建时可导出的监视栅栏，见 `src/gallium/frontends/rusticl/api/semaphore.rs`、`src/gallium/drivers/panfrost/pan_fence.c` `[SDK: include/CL/cl_ext.h:2060]`。
- `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR`（0x2056）与它的两个变体不再用于信号量：导入与导出都返回 `CL_INVALID_PROPERTY`。导入时原因行写 `handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR, import with that handle type`，导出声明时写 `handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`。不透明句柄不能表达栅栏的取值 `[推断]`：规范只说这种句柄"在 OpenCL 与兼容 API 之外用处有限"；在时间线上模拟二值同步对象又要另记下一个点，不能支持共享接口，见 `src/vulkan/runtime/vk_sync_binary.h`。外部内存的 `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` 不受影响。

失败时驱动写一行原因，交回 CL 侧之前就能看出是哪个句柄、哪一次调用：

```
panfrost: fence open failed (handle=00000000000000FF, type=0, ret=-1)
D3DKMT_OpenSyncObjectFromNtHandle2 failed: handle=00000000000000FF nt=0xC0000034 hDevice=0x4321 Flags=0x80 hSyncObject=0 (NoGPUAccess must match the creator's flags)
panfrost: fence export refused, not a shareable semaphore (handle=1911 point=0)
D3DKMTShareObjects failed: hSyncObject=1911 nt=0xC0000022 cObjects=1 ObjectAttributes.Length=48 Attributes=0x0 dwDesiredAccess=0x10000000 nt_handle=0000000000000000 (a fence created without Shared+NtSecuritySharing cannot be exported)
```

信号量的监视栅栏按 `Shared` + `NtSecuritySharing` + `NoGPUAccess`（`Flags` 0x83）建。只带 `NtSecuritySharing` 时系统回 0xC000000D，无法创建信号量；参数与系统规则见 [同步的接口](../../../umd-common/kmod-win/sync/reference.md#共享栅栏)。导入一侧按 `NoGPUAccess=1` 打开，建侧不带 `NoGPUAccess` 的栅栏会被系统拒绝，失败行写出打开用的 `Flags`。

命名句柄那条路不收（`create_fence_win32` 的 `name` 非空直接拒绝）：本实现只认 NT 句柄一种。回调传输（D3D 用户态驱动）下建、开、导出三项都拒绝，原因只写第一次，见 `src/gallium/drivers/panfrost/pan_fence.c` 与 `src/panfrost/lib/kmod/pan_wddm_fence.c`。

开发板上的判据：一致性测试 `cl_khr_semaphore` 一组，`clinterop` 的 `extsema` 四遍与 `NULL` 一步，以及 `extsema12` 的 D3D12 栅栏两个方向。`extsema` 用 D3D11 建共享栅栏、CL 侧按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 导入后两侧按应用给的值互推；`extsema12` 用 D3D12 建栅栏交给 CL 导入，CL 建可导出的信号量交给 D3D12 打开，两段都按取值互推，要设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`（`cl_khr_external_semaphore_dx_fence` 的一致性测试按功能等级 12_0 建 D3D12 设备，开发板上建不出来，见 [testing.md › 开发板上核对信号量](testing.md#开发板上核对信号量)）。判法见 [design.md › 测试程序一侧怎么建共享栅栏](design.md#测试程序一侧怎么建共享栅栏) 与 [testing.md › 每项的判据](testing.md#每项的判据)，结果见 [testing.md › 验证记录](testing.md#验证记录)。

## 限制

- 只收共享分配。导入只有 NT 句柄一条入口，句柄只从共享分配取。没建共享分配的资源没有句柄可交，因此导不进来。
- 只有本项目的 D3D 用户态驱动建的共享资源与本项目 Vulkan 驱动的导出分配能导入。别的厂商的驱动不写两级私有数据，打开在核对私有数据时被拒。
- 缓冲只比大小。对象大小不超过分配容量就收，不看行距与格式，也不要求分配来自 D3D 缓冲，见本文[导入路径](#导入路径)。描述块还原路另核宽度不超过描述块记的 `buffer_byte_size`。
- 只支持上面 8 种格式（D3D11 建的共享纹理与按句柄算布局一路）。D3D 建侧能共享的格式更多，本实现与 Vulkan 驱动取同一个交集，表外的格式导不进来。Vulkan 驱动的导出分配按描述块还原，格式按块几何与模板比，不受这 8 种限制，见[描述块还原路](#描述块还原路)。
- 多 mip、多 array、带多重采样的二维纹理与三维纹理都不从 D3D11 一侧导入。D3D 建侧只对单 mip、单 array、无多重采样的二维纹理建共享分配，其余资源取不到 NT 句柄，见 `src/gallium/frontends/d3d10umd/Resource.cpp`。
- 多 mip 与多层的 Vulkan 导出：驱动一侧按描述块还原得出来（`pan_resource_ext_mem_win32.h` 的还原计划收多级 mip 与多层），但 OpenCL 侧的对象仍只收单级单层的二维图像与缓冲——`cl_image_desc` 的 `num_mip_levels` 与 `num_samples` 只在 GL 与 D3D11 的子资源导入里有意义，rusticl 的图像对象按单级单层建（`src/gallium/frontends/rusticl/core/memory.rs`）。要按子资源导入一张多 mip 或多层的分配得改 rusticl 的图像对象模型，不在本模块范围；判据里这两例按「导入被拒」判过（`clinterop` 的 `vkexport`）。
- 旧式全局句柄（只带 `D3D11_RESOURCE_MISC_SHARED`）不收。kmod 没有按全局句柄打开的路，OpenCL 这一侧只报 NT 句柄一种类型。取舍见 [D3D11 互操作的设计](../d3d11-sharing/design.md) 的"从资源获得分配的几条路"。
- 导入的分配只按本进程打开的句柄持有引用。最后一处引用放掉时只关这个句柄，对方的分配仍在，见本文[销毁](#销毁)。
- 与本项目 Vulkan 驱动之间的端到端由 `clinterop` 的 Vulkan 对端两项覆盖（`mesa/tests/clinterop/clinterop_vk.c`，程序的第四组）：`clinterop-vulkan-mem` 判 Vulkan 导出的缓冲、线性二维图像与最优布局的二维图像能不能被 OpenCL 导入并读写一致，另判多 mip 与多层的导出按形状被拒；`clinterop-vulkan-uuid` 判两侧驱动 UUID 逐字节相同。判据见 [测试 › 开发板判据](testing.md#开发板判据) 与同目录的 `board-checks.psd1`。

## 测试

主机单测 `pan_resource_ext_mem_win32`（`src/gallium/drivers/panfrost/pan_resource_ext_mem_win32_test.c`）覆盖判定，不建屏、不访问 WDDM：

| 用例 | 输入 | 判据 |
|---|---|---|
| 常量 | `winsys_handle.h` 与 `pipe/p_defines.h` 的原值 | 本文件的句柄类型、目标类型与它们逐个相同；句柄类型与 `WINSYS_HANDLE_TYPE_FD` 同号 |
| 句柄类型 | `winsys_handle.h` 的 7 个类型，另加表外的取值 | 只有 `WINSYS_HANDLE_TYPE_WIN32_HANDLE` 通过 |
| 空句柄 | 句柄 0 与非空句柄 | 句柄 0 按 `handle is null` 拒绝，不按句柄类型拒绝；非空句柄放行 |
| 目标与层数 | 缓冲、二维纹理，三维、立方体、数组、多 mip、4 倍多重采样 | 只有单 mip 单 array 无多重采样的缓冲与二维纹理通过 |
| 格式 | 表内 8 种与表外 4 种（DXGI 0、2、45、103） | 表内通过；表外按格式拒绝；每像素 8 字节的格式在行距 7680 时装不下 |
| 行距 | 7680、7936、64、7681、1008、0、7616 | 64 的整数倍且装得下一行像素才通过 |
| 宽高 | 1920×1061 对 1920×1061、1920×1080、256×256 | 只有一致时通过 |
| 大小 | 开发板上 1920×1061 的原值：请求 8148480 字节、取整后 8151040 字节；缓冲 4096、4097、1024 | 取整后装得下才通过；多 1 字节、多 1 页都拒绝 |
| 描述块还原路（第 8 组） | 用 `pan_wddm_shared_priv_pack` 与 `struct pan_wddm_shared_desc` 打包的私有数据：5 GiB 的缓冲、线性 256×256 RGBA8、16×16 交错 100×100、AFBC 0x51 64×64 BGRA8、4 层 3 级的多层多 mip、头部有效的 128×64 线性图像，另加表外布局类别（类别 4）、表外修饰符、两平面视频、三维纹理、4 倍采样、缺 `VK_EXPORT` 位、56 字节头部、全 0 私有数据与空指针 | 前六种还原出的资源类型、格式、宽高、层数、级数、采样数、修饰符、布局类别、行距、层距、起点与布局总长逐个等于共用布局函数算出的值（`pan_wddm_shared_layout_facts_of`），且描述块过 `pan_wddm_shared_layout_check`；另六种（类别 4、表外修饰符、两平面视频、三维纹理、4 倍采样、缺 `VK_EXPORT` 位）按各自的原因拒绝并交回字段名与取值，没有描述块的三种（56 字节头部、全 0 私有数据、空指针）回 `VK_NO_DESC`（不是拒绝，调用方走按句柄算布局一路） |
| 驱动 UUID 两侧一致 | 同一组（版本号、提交号）各算一遍：`panfrost_driver_id_string` + `_mesa_sha1_compute` 与 `pan_driver_uuid` | 两次的串与 16 字节逐字节相同；串只有版本号与提交号两段、不含冒号（编译时刻的写法 `HH:MM:SS`） |

运行：

```
pwsh -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir mesa\build\x64-test
```

结果：新增的 `panfrost - mesa:pan_resource_ext_mem_win32` 通过。同一轮共 62 项，`Ok: 60`、`Fail: 1`、`Skipped: 1`；失败的是既有的 `pan_wddm_umdetw`，它注册不上 ETW provider，与本模块无关。默认 x64 构建不进 `gallium/drivers/panfrost` 的 meson.build，这条测试注册在 `src/panfrost/lib/kmod/meson.build`。

信号量的取点由主机单测 `pan_fence_sem`（`src/gallium/drivers/panfrost/pan_fence_sem_test.c`）覆盖。测试用一个上下文队列模型（队首的等待未满足时整条队列停住）重放 CTS `cl_khr_semaphore` 的 `semaphores_simple_1`、`semaphores_reuse`、`semaphores_multi_signal`、`semaphores_multi_wait`、`semaphores_cross_queues_*` 与 `semaphores_ooo_ops_*` 的序列，以及 `clinterop` `extsema` 的导入序列。判据：改后的取点全部执行完；一律等 `next` 的取点在 `semaphores_reuse` 第一轮停住，停在上下文提交点 2、完成点 1，与开发板上挂住时的最后一行提交记录（`point=2 current=1`）相同。命令同上，结果为 `panfrost - mesa:pan_fence_sem` 通过。

开发板判据（`clinterop` 的 `extmem`，开发板上 `PASS`，记录见 [testing.md › 验证记录](testing.md#验证记录)）：D3D11 建一张带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 的纹理，OpenCL 一侧导入后写一遍再读回比对。判法见 [D3D11 互操作的设计](../d3d11-sharing/design.md) 与 `clinterop` 的两项。

与本项目 Vulkan 驱动互操作的两组切片（`clinterop` 的 Vulkan 对端项，判据见 [testing.md › 开发板判据](testing.md#开发板判据) 与同目录的 `board-checks.psd1`）：`clinterop-vulkan-mem` 判 Vulkan 导出缓冲、线性二维图像与最优布局的二维图像能不能被 OpenCL 导入并读写一致，另判多 mip 与多层的导出按形状被拒；`clinterop-vulkan-uuid` 判两侧 `driverUUID` / `CL_DRIVER_UUID_KHR` 逐字节相同。这两项在 `clinterop` 里（`mesa/tests/clinterop/clinterop_vk.c`），每项的前提、四例与 `SKIP` 条件见 [testing.md](testing.md) 的 `vkexport` 与 `vkuuid` 两行。

## 外部内存的导入

rusticl 在 Windows 上按 NT 句柄导入外部内存，报两个扩展：`cl_khr_external_memory`（1.0.1）与 `cl_khr_external_memory_win32`（1.1.0）。两项只在设备的屏提供 `resource_from_handle` 与 `get_device_luid`（屏在 WDDM 适配器上）时报：开发板上的 panfrost 报这两项；x64 档的 llvmpipe 没有 `get_device_luid`，导入必失败，不报。

- 句柄类型只收一个：`CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR`（`0x2061`），即 D3D11 共享资源经 `CreateSharedHandle` 得到的 NT 句柄。旧式全局句柄、按名字打开、fd 与 dma-buf 都不收。平台与设备的三项句柄类型查询都回这一个值。
- 图像只收线性的二维：单 mip、单 array、无多重采样、不带行距与层距。行距与层距判的是应用给的原值：入口在 `host_ptr` 为空时会按宽高把这两个值补齐，补齐后的值不参与判定。句柄那一侧按线性布局（modifier 0）解释，宽高以建侧为准。缓冲的大小要非 0，且装得进 32 位行宽。
- 拒绝原因向 stderr 写一行：`rusticl: <对象>: <字段> = <取值> rejected: <原因> (count <次数>)`，同一原因只在第一次与每第 1000 次写。

接口、判定规则与全部原因文字见[参考](reference.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/lib/kmod/pan_wddm_xport.h`、`pan_wddm_kmod.c` | 按 NT 句柄打开分配、核对两级私有数据、导入成不拥有的 BO |
| `src/panfrost/lib/kmod/pan_wddm_shared_desc.h` | 资源级私有数据的头部与描述块（第 2 版 152 字节）、可共享布局表、`pan_wddm_shared_desc_check` 的逐字段核对 |
| `src/panfrost/lib/pan_wddm_shared_layout.h`、`.c` | 两个前端共用的共享布局函数、六项事实与三个打开方共用的布局核对 |
| `src/panfrost/lib/pan_driver_uuid.h` | 驱动 UUID 的串与取法，OpenCL 一侧与 Vulkan 一侧共用一份 |
| `src/gallium/drivers/panfrost/pan_bo.c` | `panfrost_bo_import_shared_nt`：按句柄去重、分配槽号、映射 GPU 地址、置 `PAN_BO_SHARED` |
| `src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h` | 收与不收的判定，只依赖标准头，主机单测包含它 |
| `src/gallium/drivers/panfrost/pan_resource.c` | `panfrost_resource_from_handle` 按导入侧描述建资源，以及拒绝时的原因行 |
| `src/gallium/drivers/panfrost/pan_fence.c`、`pan_wddm_fence.c` | 信号量落到监视栅栏：建、按 NT 句柄开、导出、CPU 与 GPU 的信号与等待 |
| `src/gallium/frontends/rusticl/rusticl_ext_mem_win32.h` | 外部内存与信号量的判定：句柄类型、标志、缓冲大小与图像形状；只依赖标准头，主机单测 `rusticl_ext_mem_win32_test.c` 包含它 |
| `src/gallium/frontends/rusticl/api/memory.rs`、`core/memory.rs`、`core/context.rs` | 外部内存的入口、属性表与逐设备的导入 |
| `src/gallium/frontends/rusticl/api/semaphore.rs`、`api/device.rs`、`core/device.rs` | 信号量的入口、句柄类型表与报项条件 |

单测的用例与运行方法见[参考 › 单测](reference.md#单测)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：外部内存与信号量的做法与设计选择。
- [platform.md](platform.md)：只属于本模块的外部规则：OpenCL 规范对句柄类型、导入形状与栅栏语义的要求。
- [reference.md](reference.md)：对外接口、句柄类型、三项查询、拒绝原因的日志行与单测。
- [testing.md](testing.md)：测试程序 clinterop 的每项判据与验证记录。
