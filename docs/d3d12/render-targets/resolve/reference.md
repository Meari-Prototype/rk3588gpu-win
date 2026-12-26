# 多重采样解析的参考

上级：[多重采样解析](README.md)。判定次序与理由见 [design.md](design.md)。

## 命令列表表的两个表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_resolve.c`，声明在同目录 `d3d12_cmd_resolve.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`。两个表项在声明与定义处都带 `APIENTRY`，装表处不加强制转换。两项都没有返回值：参数不合法写一行原因、忽略这一次调用（同一原因只写第一次），不进出错态；后端缺失与失败进入出错态并经 `pfnSetCommandListErrorCb` 报告一次。

两个 DDI 在 DDI 说明页里没有页面，参数与语义按 API `ID3D12GraphicsCommandList::ResolveSubresource` 与 `ID3D12GraphicsCommandList1::ResolveSubresourceRegion` 书写。

| 表项 | 原型 | 入参 | 说明 |
|---|---|---|---|
| `pfnResourceResolveSubresource`（下标 14） | `PFND3D12DDI_RESOURCERESOLVESUBRESOURCE` [SDK: um/d3d12umddi.h:1778-1779] | 列表句柄、目的资源、目的子资源、源资源、源子资源、`Format` | 整个源子资源解析到目的 (0,0)，方式按 `AVERAGE`，两端子资源尺寸须相同 |
| `pfnResourceResolveSubresourceRegion`（下标 54） | `PFND3D12DDI_RESOURCERESOLVESUBRESOURCEREGION_0027` [SDK: um/d3d12umddi.h:5745-5756] | 列表句柄、目的资源、目的子资源、`DstX`、`DstY`、源资源、源子资源、`pSrcRect`（可空）、`Format`、`ResolveMode` | 源矩形为空表示整个源子资源；方式 `MIN`、`MAX`、`AVERAGE`、`DECOMPRESS` 与采样器反馈的 `ENCODE`、`DECODE` 两种；`pSrcRect` 在原型里不是 const，入口不改它 |

参数次序：`PFND3D12DDI_RESOURCERESOLVESUBRESOURCE` 在头文件里没有参数名，只有类型序列（列表句柄、资源句柄、`UINT`、资源句柄、`UINT`、`DXGI_FORMAT`）。本驱动按 API 的次序解释为目的资源、目的子资源、源资源、源子资源、格式 [推断]：类型序列与 API 一致，且 Region 版的原型带名字，前五个同类参数的次序也是先目的后源 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-resolvesubresource.md:53-80]。

两个表项共用 `resolve_record`，次序：第一次调用写关键行 → 经公共解析 `d3d12_cmd_list_recording_target` 核对录制态（结束开着的渲染通道并兑现待清）→ 两端资源各核成已建出、是纹理、有后端图像 → `d3d12_resolve_plan_make` → `linear space` 一行 → 按路径调后端 → 成功写详细行。

## 前端规则的接口

声明在 `d3d12_resolve_rules.h`（header-only 的纯函数）。

| 名称 | 说明 |
|---|---|
| `struct d3d12_resolve_request` | 一次请求：源与目的的资源描述与子资源下标、`same_resource`（两端是同一个资源对象）、目的坐标、源矩形（可空）、`format`、`mode`（`D3D12DDI_RESOLVE_MODE` 原值）、`whole`（`ResolveSubresource` 一路） |
| `struct d3d12_resolve_plan` | 计划：`path`（`RESOLVE`、`COPY`、`NOTHING`、`FEEDBACK`）、`resolve`（解析区域，`path` 为 `RESOLVE` 时有效）、`copy`（拷贝区域，`path` 为 `COPY` 时有效）、`feedback`（转码的子资源、矩形、派发次数与两端偏移，`path` 为 `FEEDBACK` 时有效）、`feedback_error`（转码的第一个不合格项）、`linear_srgb` |
| `d3d12_resolve_plan_make` | 按 [design.md](design.md) 的"判定次序"出计划；返回 `D3D12_RESOLVE_OK` 或一个错误 |
| `d3d12_resolve_error_name` | 错误换成短语：入口拿它作"只写第一次"的键与日志里的原因短语 |
| `d3d12_resolve_mode_backend` | `MIN`、`MAX`、`AVERAGE` 换成 `D3D12_DRAW_RESOLVE_MODE_*`，其余回 `NONE` |

## 采样器反馈的转码

方式是 `ENCODE_SAMPLER_FEEDBACK`（4）与 `DECODE_SAMPLER_FEEDBACK`（5）时走内部计算着色器，不经 `cmd_resolve_image`：

| 项 | 取值 |
|---|---|
| 反馈图 | 方式 4 是目的，方式 5 是源；两种不透明格式之一 |
| 另一端 | 二维 `R8_UINT` 纹理（解码目的也可 `R8_TYPELESS`）或 MinMip 单层时的缓冲 |
| 子资源 | 两端都是单个，或都是 `UINT_MAX`；`UINT_MAX` 不能配矩形 |
| 矩形 | 解码坐标系，坐标非负、不超过解码宽高 |
| 派发次数 | MinMip 每层一趟；MipRegionUsed 每层每级一趟 |
| 着色器 | 六份内部着色器，按 `sfb_encode_*`、`sfb_decode_*` 选；级与级之间插计算屏障 |
| 限制 | 两端的纹理都要带 `ALLOW_UNORDERED_ACCESS` |

核对与拒绝规则见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"四种操作"与"转码两端要求 UAV 的限制"。

## 后端项与前端结构

后端表"绘制"一节的一项，声明在 `d3d12_cmd_backend.h` 的 `struct d3d12_cmd_backend`：

```
HRESULT (*cmd_resolve_image)(struct d3d12_device *dev, void *cmdbuf,
                             void *src_image, void *dst_image,
                             const struct d3d12_draw_image_resolve *region);
```

实现是 `d3d12_draw_panvk.c` 的 `d3d12_panvk_cmd_resolve_image`：设备或内部逻辑设备缺席回 `E_FAIL`；`region` 为空写一行原因、回 `E_INVALIDARG`；其余换成 `VkResolveImageInfo2`（两端布局 `VK_IMAGE_LAYOUT_GENERAL`、一个区域、`pNext` 挂 `VkResolveImageModeInfoKHR`），交给 `panvk_d3d12_internal_cmd_resolve_image`。PanVK 一侧的 `VkResult` 折算成 `HRESULT`：成功 `S_OK`，内存不足 `E_OUTOFMEMORY`，其余 `E_FAIL`。`region` 只在调用期间读取。

`struct d3d12_draw_image_resolve` 的字段：

| 字段 | 取值 | 换成 |
|---|---|---|
| `src_aspects` | `D3D12_IMAGE_ASPECT_*`，只有一位 | `srcSubresource.aspectMask` |
| `src_mip_level`、`src_base_array_layer`、`src_layer_count` | 源子资源的 mip、层与层数（层数恒为 1） | `srcSubresource` 的同名字段 |
| `src_offset[3]` | 源矩形的左、上与 0 | `srcOffset` |
| `dst_aspects` | 与 `src_aspects` 相同 | `dstSubresource.aspectMask` |
| `dst_mip_level`、`dst_base_array_layer`、`dst_layer_count` | 目的子资源的 mip、层与层数（层数恒为 1） | `dstSubresource` 的同名字段 |
| `dst_offset[3]` | `DstX`、`DstY` 与 0 | `dstOffset` |
| `extent[3]` | 区域的宽、高与 1 | `extent` |
| `mode` | 颜色与深度一面的方式（`D3D12_DRAW_RESOLVE_MODE_*`） | `VkResolveImageModeInfoKHR::resolveMode` |
| `stencil_mode` | 模板一面的方式；不是模板平面时为 `NONE` | `stencilResolveMode` |
| `flags` | `D3D12_DRAW_RESOLVE_SKIP_TRANSFER_FUNCTION` 或 0 | `VkResolveImageModeInfoKHR::flags` |

方式常量：`NONE` 0x0、`SAMPLE_ZERO` 0x1、`AVERAGE` 0x2、`MIN` 0x4、`MAX` 0x8，与 `VkResolveModeFlagBits` 相等；转换位 0x1 与 `VK_RESOLVE_IMAGE_SKIP_TRANSFER_FUNCTION_BIT_KHR` 相等。`d3d12_draw_panvk.c` 用编译期断言核对。

## PanVK 一侧的入口

`panvk_d3d12_internal_cmd_resolve_image`（声明在 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）的"绘制"一节，实现在 `panvk_d3d12_draw.c`）核对下面的调用条件后经设备分发表录 `CmdResolveImage2`；任一条不合写一行原因、返回 `VK_ERROR_INITIALIZATION_FAILED`、不录命令：

1. `device`、`cmdbuf` 与 `info` 非空。命令缓冲正在录制且不在渲染通道里由调用方保证（前端经公共解析先结束通道），本入口不核对。
2. `srcImage` 与 `dstImage` 非空。
3. 两端布局都是 `VK_IMAGE_LAYOUT_GENERAL`。
4. `regionCount` 非 0 且 `pRegions` 非空；每个区域两端的 `aspectMask` 相同、只有一位，`layerCount` 非 0。
5. 源图像采样数大于 1，目的图像采样数为 1。
6. `pNext` 上可挂 `VkResolveImageModeInfoKHR`：`resolveMode` 取 `SAMPLE_ZERO`、`AVERAGE`、`MIN`、`MAX` 之一；`stencilResolveMode` 取 `NONE`、`SAMPLE_ZERO`、`MIN`、`MAX` 之一；`flags` 只可带 `SKIP_TRANSFER_FUNCTION`；源是整数格式时 `resolveMode` 不得是 `AVERAGE`。没有挂方式结构时 `vk_meta` 按格式取缺省方式。

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。下面以 `pfnResourceResolveSubresourceRegion` 为例，`pfnResourceResolveSubresource` 的行把入口名换成它。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnResourceResolveSubresourceRegion: command list <地址>: hDstResource=<句柄> DstSubresource=<下标> DstX=<x> DstY=<y> hSrcResource=<句柄> SrcSubresource=<下标> pSrcRect=<指针> Format=<格式值> ResolveMode=<方式值>` | 关键行：入口第一次调用的全部参数（`ResolveSubresource` 一路的 `DstX`、`DstY` 为 0，`pSrcRect` 为空，`ResolveMode` 为 3） | 进程内第一次；之后只在详细开关下写 |
| `pfnResourceResolveSubresourceRegion: command list <地址> is <状态>, the call is rejected` | 公共解析的状态门拒绝（已建与已关闭） | 第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址> was not created (magic 0x<值>), the call is rejected` | 列表没有建出 | 第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: <source 或 destination> resource <地址> is not a created texture, the resolve is skipped` | 该端资源句柄为空或没有建出 | 每端第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: <source 或 destination> resource <地址> type=<类型> is not a texture, the resolve is skipped` | 该端是缓冲 | 每端第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: <source 或 destination> texture <地址> has no backend image, the resolve is skipped` | 该端纹理没有后端图像 | 每端第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: <原因短语>: source <地址> format=<格式值> samples=<采样数> subresource=<下标>, destination <地址> format=<格式值> samples=<采样数> subresource=<下标>, DstX=<x> DstY=<y>, pSrcRect=<指针> (<左>,<上>)-(<右>,<下>), Format=<格式值> ResolveMode=<方式值>, the resolve is skipped` | 规则拒绝；原因短语见下表；`pSrcRect` 为空时四个坐标写 0 | 每个原因第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: Format=<格式值> is sRGB but the source image format <格式值> is not, the samples are resolved in linear space` | `linear space` 一行：`Format` 是 sRGB 而源图像格式不是，仍然解析、按线性值合成 | 第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: this build has no command resolve image backend, the resolve is not recorded` | 后端缺 `cmd_resolve_image`，进入出错态 | 第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: backend cmd_resolve_image returned HRESULT 0x<码>, the resolve is not recorded` | 后端解析失败，进入出错态 | 第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: this build has no command copy image backend, the decompress copy is not recorded` | `DECOMPRESS` 非原地一路后端缺 `cmd_copy_image`，进入出错态 | 第一次 |
| `pfnResourceResolveSubresourceRegion: command list <地址>: backend cmd_copy_image returned HRESULT 0x<码>, the decompress copy is not recorded` | `DECOMPRESS` 非原地一路后端拷贝失败，进入出错态 | 第一次 |
| `d3d12_panvk_cmd_resolve_image: invalid argument: region is NULL, return E_INVALIDARG (0x80070057)` | 转接收到空区域 | 第一次 |
| `panvk_d3d12: resolve image rejected: ...` | PanVK 一侧的调用条件不合；行内写出不合格的字段与取值 | 每类第一次 |
| 详细开关：`pfnResourceResolveSubresourceRegion: command list <地址>: in-place decompress of resource <地址> subresource <下标>, nothing recorded` | `DECOMPRESS` 原地，什么也不录 | 每次详细开关下 |
| 详细开关：`pfnResourceResolveSubresourceRegion: command list <地址>: resolved texture <地址> subresource <下标> into texture <地址> subresource <下标>: mode 0x<值> stencil 0x<值> flags 0x<值>, src=<x>,<y> dst=<x>,<y> extent=<宽>x<高>` | 解析或拷贝录成；拷贝一路的三个方式字段写 0 | 每次详细开关下 |

规则拒绝的原因短语（`d3d12_resolve_error_name`，共 13 个；表外的值回 `unknown`）：

| 短语 | 含义 |
|---|---|
| `ok` | 计划成功，不写拒绝行 |
| `resolve mode out of range` | 方式大于 5（表外的值） |
| `sampler feedback transcode` | 方式 4、5 的转码核对不通过；第一个不合格项的字段、原值与原因在计划里，入口写进拒绝行 |
| `resolve dimension` | 两端不都是二维纹理 |
| `resolve subresource` | 子资源下标越界，或描述的 mip 级数、层数、平面数为 0 |
| `resolve plane mismatch` | 两端子资源的平面（aspect）不同 |
| `resolve sample count` | 采样数不合：`DECOMPRESS` 两端不等；其余方式源不足 2 或目的不是 1 |
| `resolve format` | `Format` 是 `UNKNOWN` 或无类型母格式 |
| `resolve format family` | `Format`、源与目的格式不在同一族；`Format` 不属于任何族时三者不是同一个值 |
| `resolve integer average` | 方式是 `AVERAGE`，而平面是模板或 `Format` 是纯整数格式 |
| `resolve source rect` | 源矩形有负坐标、为空或越出源 mip |
| `resolve extent mismatch` | `ResolveSubresource` 一路两端子资源的宽高不同 |
| `resolve destination range` | 目的坐标加区域宽高越出目的 mip（按 64 位计算，含回绕） |

原因键：`command list not created`、`rejected by state`（公共解析，[命令列表的参考](../../commands/command-lists/reference.md)）、`resolve source resource`、`resolve destination resource`、`resolve source type`、`resolve destination type`、`resolve source image`、`resolve destination image`、规则拒绝的 12 个短语（`ok` 除外）、`resolve srgb format on a linear image`、`no command resolve image backend`、`backend resolve image failed`、`no command copy image backend`、`backend copy image failed`、`null resolve region`。

## 与其它入口的关系

- 渲染通道：解析经公共解析录在通道之外，公共解析在解析之前结束开着的通道并兑现待清（[渲染通道推断的参考](../pass-inference/reference.md)）。
- 纹理拷贝：`DECOMPRESS` 非原地一路经后端表的 `cmd_copy_image`，与 `CopyTextureRegion` 共用后端项（[纹理拷贝](../../draw/texture-copy/README.md)）。
- 呈现：`pfnBlt` 的解析分路自行判定，与本模块共用后端项 `cmd_resolve_image`（[呈现的 DXGI DDI](../../present/dxgi-ddi/README.md)）。
