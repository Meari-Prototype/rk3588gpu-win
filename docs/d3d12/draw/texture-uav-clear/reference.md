# 纹理 UAV 清除的参考

上级：[纹理 UAV 清除](README.md)。分支与理由见 [design.md](design.md)。

## 命令列表表的两个表项

两个表项与缓冲 UAV 清除共用，实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_clear.c`，声明在同目录 `d3d12_cmd_clear.h`。`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 5 与 6（`d3d12_ddi_members.h`）。

| 表项 | 原型 | 入参 |
|---|---|---|
| `pfnClearUnorderedAccessViewUint`（下标 5） | `PFND3D12DDI_CLEAR_UNORDERED_ACCESS_VIEW_UINT_0003` | 列表、GPU 句柄、CPU 句柄、资源、四个 `UINT`、矩形个数、矩形数组 |
| `pfnClearUnorderedAccessViewFloat`（下标 6） | `PFND3D12DDI_CLEAR_UNORDERED_ACCESS_VIEW_FLOAT_0003` | 同上，四个值换成 `FLOAT` |

两个原型都没有返回值，参数次序与 D3D12 API 相同；`D3D12DDI_RECT` 就是 Win32 的 `RECT`（左、上、右、下四个 `LONG`）[SDK: um/d3d12umddi.h:2005-2021]、[SDK: um/d3d12umddi.h:806]。

GPU 句柄不用：本驱动按 CPU 句柄取回 16 字节视图参数（`d3d12_descriptor_view_from_cpu_handle`）。视图类别决定分派：`D3D12_DESCRIPTOR_VIEW_UAV_TEXTURE`（取值 9）走本模块的纹理分支，原始、结构化与类型化视图走缓冲分支（[缓冲 UAV 清除](../../commands/uav-clear/reference.md)），视图参数全零（类别 0）时两个分支都不处理。

参数不合法写一行原因、忽略这一次调用，不进入出错态；后端缺失与后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报告一次（公共入口在 `d3d12_cmd_list_state.c`，见[命令列表的参考](../../commands/command-lists/reference.md)）。矩形个数非 0 而数组为空时写原因、整张不清。

## 视图参数

纹理视图的 16 字节按下面的读法取（[描述符堆的参考](../../binding/descriptor-heaps/reference.md)的"视图参数"）：

| 字段 | 含义 |
|---|---|
| `kind` | `D3D12_DESCRIPTOR_VIEW_UAV_TEXTURE` |
| `format` | 视图的 DXGI 格式 |
| `element_bytes` | 低 8 位是起始 mip，高 8 位是级数 |
| `first_element` | 层范围的起点：一维与二维的数组层、立方的面、三维的 z 片 |
| `element_count` | 层数 |

视图范围按交下来的资源再核一次：起始 mip 小于资源的 mip 级数、起始 mip 加级数不超过级数、层数非 0、起始层加层数不超过该 mip 的层数或 z 片数。视图参数里没有资源指针，核不过说明交下来的资源不是视图所属的那一个，写原因跳过。

## 整张清除

矩形个数为 0 时，经后端表的 `cmd_clear_color_image` 清整个视图：

| 字段 | 取值 |
|---|---|
| 图像 | 资源的后端图像（`resource->texture.image`） |
| 布局 | `D3D12_DRAW_IMAGE_LAYOUT_GENERAL`（1），与 `VK_IMAGE_LAYOUT_GENERAL` 相等（`d3d12_draw_panvk.c` 的编译期断言） |
| 清除值 | 四个 32 位字，按位复制进 `VkClearColorValue` 的 `uint32` 分量 |
| 子资源范围 | 一个范围：aspect 是颜色（`D3D12_IMAGE_ASPECT_COLOR`）、mip 从视图的起始 mip 起、级数是视图的级数、层从视图的起始层起、个数是视图的层数 |

三维纹理的范围固定成整个 mip（起始层 0、层数 1）：`CmdClearColorImage` 的范围按层清，视图只覆盖一部分 z 片时整张清除会写到视图之外，此时写原因跳过。

转接在 `d3d12_panvk_cmd_clear_color_image`：把前端结构换成 `VkClearColorValue` 与一个 `VkImageSubresourceRange`，调 `panvk_d3d12_internal_cmd_clear_color_image`，`VkResult` 按本节的规则折算成 `HRESULT`。设备没有内部逻辑设备时返回 `E_FAIL`；图像、清除值或范围为空时写一行原因、返回 `E_INVALIDARG`。

PanVK 一侧的 `panvk_d3d12_internal_cmd_clear_color_image` 核对四项后经设备分发表录 `CmdClearColorImage`：设备、命令缓冲、图像、清除值与范围数组非空，范围个数非 0；布局是 `VK_IMAGE_LAYOUT_GENERAL`；每个范围的 `aspectMask` 恰是颜色一位。任一项不合时写原因并返回 `VK_ERROR_INITIALIZATION_FAILED`，同一原因只写第一次。

## 带矩形的清除

矩形个数大于 0 时：

1. 核对视图格式能否当颜色附件：判据与建资源时给带 UAV 标志的纹理加 `COLOR_ATTACHMENT` 用途的那一组条件相同，另要求视图格式自己也能作渲染目标（视图可以是格式族里的另一个成员）。不成立时写原因跳过这一次清除。
2. 按起始 mip 的宽高把每个矩形求交，全部为空时什么也不录（详细开关下写一行）。矩形数组用主机内存临时存放，用完释放。
3. 取视图：键是 `D3D12_TEXTURE_VIEW_CLASS_UAV`、视图格式、起始 mip 与级数、起始层与层数、维度；命中纹理的视图缓存时直接取得该视图，没有时建出并缓存（`d3d12_texture_view_get`）。
4. 开一个只含该视图的小通道：颜色附件槽 0、aspect 是颜色、清除值是四个 32 位字、宽高是该 mip 的尺寸、层范围是视图的层范围；加载方式是 `LOAD`，矩形之外的像素保留（`d3d12_cmd_pass_open_for_binding`）。
5. 经后端表的 `cmd_clear_attachments` 交一个 `VkClearAttachment` 与求交后的矩形数组，随后结束通道（`d3d12_cmd_pass_end`）。

后端表的两个表项与结构：

| 项 | 入参 |
|---|---|
| `cmd_clear_color_image` | 设备、命令缓冲、图像、布局、四个 32 位值、一个子资源范围（`struct d3d12_draw_image_range`：aspect、mip 与层） |
| `cmd_clear_attachments` | 设备、命令缓冲、附件数组（`struct d3d12_draw_clear_attachment`：aspect、颜色槽号、四个 32 位值）、矩形个数与矩形数组（`struct d3d12_draw_clear_rect`：x、y、宽、高、起始层与层数） |

## 与两方的接口

| 接口 | 位置 | 用途 |
|---|---|---|
| `d3d12_cmd_list_dispatch_target` | `d3d12_cmd_list_state.c` | 按转换表核对录制态，交出设备与当前命令缓冲；结束开着的渲染通道并兑现待清 |
| `d3d12_descriptor_view_from_cpu_handle` | `d3d12_descriptor_heap.c` | 由 CPU 句柄取视图参数 |
| `d3d12_resource_is_created`、`d3d12_resource_desc` | `d3d12_resource.h` | 资源的建成标记与描述（`ResourceType`、`Format`、宽高、mip、层数） |
| `d3d12_texture_rules_mip_levels`、`d3d12_texture_rules_layer_count`、`d3d12_texture_view_mip_depth` | `d3d12_texture_rules.h`、`d3d12_texture_view.h` | 资源的 mip 级数、层数与三维 mip 的 z 片数 |
| `d3d12_uav_clear_texture_value` | `d3d12_uav_clear_rules.h` | 由视图与四个值算清除值的类别与四个 32 位字 |
| `d3d12_draw_clear_rect_clip` | `d3d12_draw_rules.h` | 矩形按该 mip 求交，层范围取整个视图 |
| `d3d12_texture_view_image_params`、`d3d12_texture_view_get` | `d3d12_texture_view.h` | 由视图参数与资源取或建 UAV 视图 |
| `d3d12_cmd_list_pass_rw`、`d3d12_cmd_pass_open_for_binding`、`d3d12_cmd_pass_end` | `d3d12_cmd_pass.h` | 开与结束只含一个附件的通道 |

## 日志行

同一原因只写第一次，之后只计数；计数由 `CloseAdapter` 的汇总行写出。成功的清除只在详细开关下写一行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `<入口名>: command list <地址>: descriptor index <下标>: resource <地址> ResourceType=<值> is not a texture, the clear is skipped` | 资源不是一维、二维或三维纹理 | 第一次 |
| `<入口名>: ... resource <地址> (mips <值>, layers or slices <值>) does not cover the view range mip <值>+<值> layers <值>+<值>, the resource is not the one the view was created from, the clear is skipped` | 视图的 mip 或层范围超出资源 | 第一次 |
| `<入口名>: ... the view covers slices <值>+<值> of the <值>x<值>x<值> mip <值> texture at resource <地址>, a whole-image clear clears every slice of the mip, the clear is skipped` | 三维的整张清除只覆盖部分 z 片 | 第一次 |
| `<入口名>: ... view format <值> of resource <地址> (format <值>) has no color attachment feature, the rect clear of <值> rect(s) is skipped, the whole-view clear still works` | 视图格式不能当颜色附件，带矩形的清除跳过 | 第一次 |
| `<入口名>: ... NumRects=<值> is too large for a clear rect array, the clear is skipped` | 矩形数组的字节数溢出 | 第一次 |
| `<入口名>: ... cannot allocate <值> clear rect(s), the clear is skipped` | 矩形数组的主机内存不足 | 第一次 |
| `<入口名>: ... all <值> clear rect(s) are empty after clipping to the <值>x<值> mip, nothing recorded` | 矩形求交后全为空 | 详细开关下 |
| `<入口名>: ... this build has no clear color image backend, the clear is not recorded, report E_FAIL (0x80004005)`；带矩形：`... this build has no clear attachments backend, the clear is not recorded, report E_FAIL (0x80004005)` | 后端项缺失 | 第一次；进入出错态并报告一次 |
| `<入口名>: ... backend cmd_clear_color_image returned HRESULT 0x<值> (image <地址>, mip <值>+<值>, layers <值>+<值>), the clear is not recorded`；带矩形：`... backend cmd_clear_attachments returned HRESULT 0x<值> (view <地址>, <值> rect(s)), the clear is not recorded` | 后端失败 | 第一次；进入出错态并报告一次 |
| 详细开关：`<入口名>: command list <地址>: descriptor index <下标>: texture <地址> mip <值>+<值> layers <值>+<值> cleared whole with class <值>`；带矩形：`... texture <地址> mip <值> layers <值>+<值> cleared in a single-attachment pass: <值> rect(s), class <值>` | 清除录成 | 每次详细开关下 |

规则头的拒绝（视图格式换不出 pipe 格式、不是未压缩 RGBA、分量位宽换算不出、浮点清除落在整数格式等）经 `d3d12_cmd_clear_reject` 写一行，键与原因串见[缓冲 UAV 清除的参考](../../commands/uav-clear/reference.md)的"日志行"；纹理分支多出一句 `view kind UAV_TEXTURE`。
