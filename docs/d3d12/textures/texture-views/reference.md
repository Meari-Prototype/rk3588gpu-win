# 纹理视图的参考

上级：[纹理视图](README.md)。规则、校验次序与编码的理由见 [design.md](design.md)。

## 后端表的视图两项

两项是 `struct d3d12_device_backend` 的 `image_view_create` 与 `image_view_destroy`（mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`）。实现是 `src/panfrost/d3d12/d3d12_texture_panvk.c` 的同名函数，由 `src/panfrost/d3d12/d3d12_device_panvk.c` 填进 `d3d12_device_backend_panvk`。视图句柄按不透明指针传递（PanVK 的 `VkImageView`），前端只存与传，不解引用。

| 项 | 入参要点 | 交出 | 返回 |
|---|---|---|---|
| `image_view_create` | 视图参数、两个输出 | 视图句柄与两份 32 字节硬件描述 | 成功 `S_OK`；内存不足 `E_OUTOFMEMORY`；其余失败 `E_FAIL` |
| `image_view_destroy` | 视图句柄 | 无 | 无 |

- 返回码在 `d3d12_texture_panvk.c` 里折算：`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，其余非 `VK_SUCCESS` 折算成 `E_FAIL`，规则见[内部接口的返回码](../../backend/internal-api/reference.md)。
- 内部逻辑设备为空时写一行 `d3d12_panvk_image_view_create: cannot use the internal PanVK device: …` 并回 `E_FAIL`；同一原因只写第一次。销毁项在同样条件下只写一行原因、什么也不做。
- 建视图的拒绝由两层写原因：本文件判参数与格式能否换算，PanVK 一侧判维度、aspect 与范围（[内部接口的参考](../../backend/internal-api/reference.md)的"纹理一节的接口"与日志表）。两层都写出对象、字段与取值。

## 视图参数

`struct d3d12_image_view_params`（`d3d12_draw_types.h`，`d3d12_device.h` 包含它）装一次建视图的输入，字段与 PanVK 一侧的 `struct panvk_d3d12_image_view_params` 一一对应。前端填这张表，由 PanVK 一侧拼出 `VkImageViewCreateInfo` 建视图（[design.md](design.md)的"一条建视图的路"）。

| 字段 | 内容 |
|---|---|
| `image` | 纹理对象建出的图像（`VkImage`，不透明指针） |
| `format` | 视图格式的 pipe 格式数值；`d3d12_texture_panvk.c` 经 `d3d12_panvk_vk_format` 换 `VkFormat` |
| `type` | 视图维度，取 `D3D12_IMAGE_VIEW_TYPE_*`（一维、二维、三维、立方与三种数组） |
| `aspects` | `D3D12_IMAGE_ASPECT_*` 的位：颜色、深度、模板，可组合 |
| `base_mip_level`、`level_count` | mip 范围的起点与个数；个数是明确值，不支持"取剩余" |
| `base_array_layer`、`layer_count` | 数组层或立方面范围的起点与个数；三维视图恒为 0 与 1，二维数组视图看三维图像时是 z 片 |
| `components[4]` | 分量映射，次序 R、G、B、A，取 `D3D12_IMAGE_VIEW_SWIZZLE_*`；SRV 已含视图格式固有的重排 |
| `usage` | 视图用途，取值同 `VkImageUsageFlags`：SRV `SAMPLED`、UAV `STORAGE`、RTV `COLOR_ATTACHMENT`、DSV `DEPTH_STENCIL_ATTACHMENT` |
| `z_slice_offset`、`z_slice_count` | 三维 UAV 的 `FirstWSlice` 与 `WSize`，存储描述按它们取片；其余视图为 0 |
| `min_lod` | SRV 的最小 LOD，按图像的 mip 号计，0 表示不钳制；不超过视图最后一级 |

- 两份描述都交出，由调用方按视图类别挑（SRV 取 `texture`、UAV 取 `storage`）；只有 `usage` 带 `STORAGE` 的视图写存储描述。
- 维度、aspect 位与分量映射的常量取值与 Vulkan 的 `VkImageViewType`、`VkImageAspectFlags`、`VkComponentSwizzle` 相等，由 `d3d12_texture_panvk.c` 的编译期断言逐项核对；`d3d12_draw_types.h` 与 `d3d12_device.h` 都不引 Vulkan 头。
- 参数只在本项调用期间读取，调用方不得把它存进纹理对象；建视图之后前端只保留视图句柄、两份描述与缓存的键。

## 压缩资源的非压缩视图的范围

`d3d12_texture_view_block_cast_range_valid`（`src/panfrost/d3d12/d3d12_texture_view_rules.h`）核一项：资源格式压缩而视图格式非压缩时，视图只许一级 mip、一层。本项在 SRV 与 UAV 的参数换算里调用；UAV 的 mip 恒为一级，只可能核层数；三维视图的第三维是深度不是数组层，只核 mip 一级；RTV 与 DSV 不支持压缩格式的资源，不核。其余组合不核。

| 函数 | 判定条件 | 拒绝原因原文 | 写进日志的字段 |
|---|---|---|---|
| `d3d12_texture_view_block_cast_range_valid` | 资源格式压缩、视图格式非压缩时，mip 数不等于 1，或一维、二维数组的层数（立方的面数）不等于 1 | `a view of a compressed resource with an uncompressed format must have one mip level and one array slice` | `MipLevels`（值为 mip 数）或 `ArraySize`（值为层数），连同对象与原因串写进拒绝行 |

- 拒绝经 `struct d3d12_texture_rules_error` 交出字段名、原值与原因串；调用方（`d3d12_buffer_view.c`）写一行 `<入口>: descriptor heap <…> index <…> resource <…>: <SRV|UAV> view rejected: <字段>=<原值> <原因>, the descriptor is null`，同一原因只写第一次。
- 依据与理由见 [可转换格式列表](../relaxed-cast/design.md) 的"压缩资源的非压缩视图"与 [design.md](design.md) 的"校验"。

## 两份 32 字节描述

`struct d3d12_image_view_descs`（`d3d12_draw_types.h`）装建视图交回的两份 Valhall 纹理描述，`texture` 是采样视图（SRV）用的纹理描述，`storage` 是存储视图（UAV）用的存储描述。

- 字节是 PanVK 为这个视图写下的：入口从视图自己的描述表复制，不重算、不改写（编码口径见 [design.md](design.md)的"两份 32 字节描述"）。
- 视图用途不带 `STORAGE` 时 `storage` 为全 0；纹理描述总能写出。
- 描述里的数据地址（第 4 个字起的 64 位 `Surfaces` 字段）指向视图自己的描述表。同一图像上的两个视图只在这一字段上不同，其余 24 字节相同。
- 描述被写进描述符记录之后，视图必须存活；视图缓存在图像之前拆。
- 两份描述的字节数由 `D3D12_IMAGE_VIEW_DESC_BYTES`（32）与 PanVK 一侧的 `PANVK_D3D12_IMAGE_VIEW_DESC_BYTES` 相等，编译期核对。

## 渲染目标视图与深度模板视图的入口

两项是 `pfnCreateRenderTargetView`（`D3D12DDIARG_CREATE_RENDER_TARGET_VIEW_0002`）与 `pfnCreateDepthStencilView`（`D3D12DDIARG_CREATE_DEPTH_STENCIL_VIEW`），实现在 `src/panfrost/d3d12/d3d12_texture_view.c`，由 `d3d12_descriptor_area.c` 装进设备核心表。入口没有返回值，不调用 `pfnSetErrorCb`。

| 项 | 描述 | 目的堆 | 写进记录 |
|---|---|---|---|
| `d3d12_render_target_view_create` | 四种纹理维度（一维、二维、三维、立方）；只有一级 `MipSlice` | `D3D12DDI_DESCRIPTOR_HEAP_TYPE_RTV` | 56 字节载荷 |
| `d3d12_depth_stencil_view_create` | 一维、二维、立方；三维维度拒绝；`Flags` 是只读标志 | `D3D12DDI_DESCRIPTOR_HEAP_TYPE_DSV` | 56 字节载荷 |

载荷是记录的第 0～55 字节（`struct d3d12_texture_target_record`，`d3d12_texture_view.h`）。记录的第 56～63 字节是所属堆的地址，由建堆写入。

| 字节 | 内容 |
|---|---|
| 0～7 | 视图句柄（PanVK 的 `VkImageView`，按 64 位存放） |
| 8～11 | DXGI 格式 |
| 12～15 | `MipSlice` |
| 16～19 | 层范围的起点 |
| 20～23 | 层数 |
| 24～27 | 二维的 `PlaneSlice`，其余为 0 |
| 28～31 | DSV 的只读标志原值，RTV 为 0 |
| 32～39 | 所属资源对象（`struct d3d12_resource`）的地址，按 64 位存放 |
| 40～43 | 该 mip 的宽（mip 0 的虚拟尺寸逐级减半，最少 1） |
| 44～47 | 该 mip 的高（一维纹理是 1） |
| 48～55 | 保留，写 0 |

- 这两类堆只在 CPU 侧使用，没有 GPU 内存与 GPU 数组；记录经 `d3d12_descriptor_write` 写到 CPU 侧。记录区之后的 16 字节视图参数在两类堆上保持空视图。
- 空资源（`hDrvResource.pDrvPrivate` 为空）与各项拒绝都写成 56 字节全零的空记录；目的句柄不在对应类型的堆里或为 0 时不写记录。
- 缓冲的 RTV（`ResourceDimension` 是 `D3D12DDI_RD_BUFFER`）不在本入口处理：按元素窗口绑定的缓冲渲染目标归 `D12-RT-BIND`。本入口写原因、写空。DSV 没有缓冲维度。
- 视图的换算与缓存与 SRV、UAV 共用 `d3d12_texture_view_image_params` 与 `d3d12_texture_view_get`；后端建视图的失败行见下面的"失败与日志行"。
- 命令一侧按 CPU 句柄读整份载荷的入口是 `d3d12_texture_target_record_read`：句柄不在期望类型的堆里、句柄为 0 或输出为空时回假，原因由调用方写。`OMSetRenderTargets` 经它把记录复制进命令列表的绑定快照（[渲染目标绑定的参考](../../render-targets/rt-binding/reference.md)）。

拒绝行（写原因；把记录写成空还是不动记录见各行）：

| 日志行（原文的格式） | 含义 |
|---|---|
| `<入口>: hDevice is NULL, the target view record is not written` | 设备为空 |
| `<入口>: desc is NULL, DestDescriptor.ptr=<…>, the target view record is not written` | 描述为空 |
| `<入口>: DestDescriptor.ptr=0, the target view record is not written` | 目的句柄为 0 |
| `<入口>: DestDescriptor.ptr=<…> is not in a <RTV\|DSV> heap, the target view record is not written` | 目的句柄不在对应类型的堆里 |
| `<入口>: … resource <…> is a buffer (ResourceType=<…>), ResourceDimension=<…> (<RTV\|DSV> view): buffer render target views are not handled by this entry, the target view record is written empty` | 缓冲的 RTV 或 DSV |
| `<入口>: descriptor heap <…> index <…> resource <…>: <类别> view rejected: <字段>=<原值> <原因>, the target view record is written empty` | 视图规则拒绝（`d3d12_texture_view_rules.h` 给出的第一个不合格字段） |
| `<入口>: descriptor heap <…> index <…> resource <…> is not a created resource/resource type …, the target view record is written empty` | 资源没有建出或不是纹理 |

## 失败与日志行

本文件的拒绝都回 `E_FAIL`，写出的行首是入口名 `d3d12_panvk_image_view_create`，同一原因只写第一次：

| 日志行（原文的格式） | 含义 |
|---|---|
| `<入口>: params is <…>, image is <…>, return E_FAIL (0x80004005)` | 视图参数为空或图像为空 |
| `<入口>: out_view is <…>, out_descs is <…>, image is <…>, return E_FAIL (0x80004005)` | 两个输出为空 |
| `<入口>: view format <取值> has no Vulkan counterpart, type <维度>, aspects 0x<位>, return E_FAIL (0x80004005)` | pipe 格式没有 Vulkan 对应项 |
| `<入口>: view format <取值> is outside enum pipe_format (0 to <上限>), type <维度>, return E_FAIL (0x80004005)` | pipe 格式的数值越出格式表 |
| `<入口>: components {<r>, <g>, <b>, <a>} have a value outside identity to A (0 to 6), format <取值>, return E_FAIL (0x80004005)` | 分量映射有一个取值越出 `VkComponentSwizzle` |
| `<入口>: cannot use the internal PanVK device: dev is <…>, logical device is <…>, return E_FAIL (0x80004005)` | 设备或内部逻辑设备为空 |

- 视图维度与图像类型不相容、aspect 不在图像里或视图格式不覆盖它、视图用途不在图像的用途里、mip 与层范围越界或个数为 0、z 片范围越过这一级的深度或带在非三维视图上、最小 LOD 是 NaN、负数或高过视图最后一级：由 PanVK 一侧判并写 `panvk_d3d12: image view create rejected: …` 行，返回 `VK_ERROR_INITIALIZATION_FAILED`，本文件折算成 `E_FAIL`。行的原文见[内部接口的参考](../../backend/internal-api/reference.md)的日志表。
- 经设备分发表建视图失败时 PanVK 一侧写一行 `panvk_d3d12: image view create rejected: format <号>, type <号>, aspects 0x<…>: CreateImageView failed (VkResult <值>), no object was built`，失败原样返回它的 `VkResult`。
- 失败时两个输出不写，不留对象。
- 详细开关（`RK_D3D12_VERBOSE=1`）打开时，带最小 LOD 的 SRV 在换算建视图参数时写一行 `d3d12_texture_view_image_params: resource <…>: SRV format <号>, mips <起>+<数>: ResourceMinLODClamp <值>, Minimum LOD <视图空间值> written as <定点值> (view space, 8 fractional bits)`；钳制值 1.5、视图从第 0 级起时是 `Minimum LOD 1.5 written as 384`。
- 最小 LOD 高过视图最后一级时，SRV 入口写一行拒绝（`ResourceMinLODClamp=<24.8 定点值> (24.8 fixed point) is above the view's last mip level, the view reads as empty`）并写空描述。

## 次序与所有权

- 两项在建设备之后、拆内部逻辑设备之前调用；视图在图像之前拆。
- 建成的视图归调用方，用 `image_view_destroy` 拆；拆视图不改变图像与内存对象。
- 入口不加锁：同一图像的视图建、拆由调用方串行化。
