# 纹理拷贝的参考

上级：[纹理拷贝](README.md)。判定与理由见 [design.md](design.md)。

## 命令列表表的一项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_tcopy.c`，声明在同目录 `d3d12_cmd_tcopy.h`；足迹换算的纯函数在 `d3d12_tcopy_rules.h`。`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 10。入口没有返回值：参数不合法写一行原因、跳过（同一原因只写第一次），录制中后端缺失与失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次（[命令列表的参考](../../commands/command-lists/reference.md)）。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_recording_target`，它在回真之前结束开着的渲染通道。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnCopyTextureRegion`（下标 10，`PFND3D12DDI_COPYTEXTUREREGION_0003`）[SDK: um/d3d12umddi.h:1781-1784] | 列表句柄、目的缓冲放置、目的放置资源、目的 x/y/z、源缓冲放置、源放置资源、源方框 | 按两端的布局分三种组合：纹理到缓冲、缓冲到纹理、纹理到纹理；两端都是缓冲足迹或表外布局时写原因跳过 |

纹理一侧的放置资源布局是 `SELECT_SUBRESOURCE`，子资源取它的缓冲放置的 `BaseAddress.UMD.Offset`；缓冲一侧是两种足迹之一，足迹的起点（字节偏移）取它的缓冲放置的 `BaseAddress.UMD.Offset`。DDI 把 API 的三个目的坐标原样转交 [SDK: um/d3d12umddi.h:1781-1784]。三种组合的坐标系与 vkd3d-proton 的 `d3d12_command_list_init_copy_texture_region` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:10239-10370]：

| 组合 | 源方框 | `DstX`、`DstY`、`DstZ` | 参考 |
|---|---|---|---|
| 纹理到缓冲（源 0x40、目的 1 或 2） | 图像偏移与大小 | 目的足迹内按纹素计的位置，换成缓冲偏移 | `vk_image_buffer_copy_from_d3d12` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9581-9613] |
| 缓冲到纹理（源 1 或 2、目的 0x40） | 源足迹内按纹素计的区域，换成缓冲偏移 | 图像偏移 | `vk_buffer_image_copy_from_d3d12` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9508-9579] |
| 纹理到纹理（两端 0x40） | 源图像偏移与大小 | 目的图像偏移 | `vk_image_copy_from_d3d12` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9622-9713] |

目的是足迹时足迹按纹理看待，"If the resources are buffers, all coordinates are in bytes" 只适用于两端都是缓冲的拷贝，本入口不收这种组合（两端都是缓冲走 `pfnCopyBufferRegion`）。

## 三种布局

`D3D12DDIARG_PLACED_RESOURCE` 的 `Layout` 与 `pLayout` 一起描述一侧的拷贝位置 [SDK: um/d3d12umddi.h:1528-1573]：

| `Layout` | `pLayout` | 字段 | 起点 |
|---|---|---|---|
| 1 `PLACED_PHYSICAL_SUBRESOURCE_PITCHED` | `D3D12DDIARG_PHYSICAL_SUBRESOURCE_PITCHED_LAYOUT` | 格式、物理宽高（按块对齐后的纹素数）与片数、行距、片距 | `BaseAddress.UMD.Offset`（缓冲偏移） |
| 2 `PLACED_VIRTUAL_SUBRESOURCE_PITCHED` | `D3D12DDIARG_VIRTUAL_SUBRESOURCE_PITCHED_LAYOUT` | 格式、虚拟宽高深（纹素）、物理宽高（纹素，可为 0）与片数、行距、片距 | 同上 |
| 0x40 `SELECT_SUBRESOURCE` | 不使用 | 格式与尺寸取纹理描述，子资源取 `BaseAddress.UMD.Offset` | `BaseAddress.UMD.Offset`（子资源下标） |

两种足迹的 `PhysicalWidth` 与 `PhysicalHeight` 按纹素读（按块对齐后的纹素数），块数是它们向上取整除以块宽、块高；`PhysicalDepth` 是片数。DDI 头把这三个字段注释为 "Block dimensions" [SDK: um/d3d12umddi.h:1549-1551]，字面可理解为"以块为单位"，开发板实测运行时交的是纹素数：

- BC1 64×64 单级纹理：应用的 `GetCopyableFootprints` 给出 `Width=64`、`Height=64`、`RowPitch=256`、16 个块行、`TotalBytes=3968`；运行时交给驱动 `layout=1 format=71 physical=64x64x1 pitch=256 slice=4096`。片距 4096 是 16 个块行乘 256。
- BC1 62×62 单级纹理：应用足迹同为 `Width=64`、`Height=64`，运行时同样交 `physical=64x64x1`，即按块对齐后的纹素数，不是 62，也不是块数 16。
- BC1 60×60 的 mip 1（30×30）：应用足迹 `Width=32`、`Height=32`，运行时交 `physical=32x32x1 pitch=256 slice=2048`。

按块数解释时，64 个 8 字节的块一行是 512 字节，大于行距 256，拷贝会被当作行距不足跳过；60×60 的 mip 1 按块数解释时虚拟高度是 128，图像高度比实际多出 3 倍。解析的结果是：`physical[]` 存块数（第三维是片数），`virtual[]` 存纹素（物理布局取 `Physical*` 原值），`layout_physical[]` 存原值供日志写出。虚拟布局的 `Virtual*` 按纹素计 [SDK: um/d3d12umddi.h:1560-1565]；其 `Physical*` 不为 0 时与物理布局同一口径，为 0 的维按 `Virtual*` 换算块数。开发板上运行时只用过布局 1，还没有见过布局 2：布局 2 没有实收值，它的 `Physical*` 按纹素读是按布局 1 的实收值同口径推断的 [推断]。

块几何取 `d3d12_texture_rules_block_geometry`：BC1～BC7 是 4×4 的块，其余格式是 1×1；块字节数取格式表，压缩格式是一个块的字节数。

**打包 4:2:2 格式（YUY2）的像素换算**。D3D12 一侧按像素描述 YUY2：运行时的格式表把 YUY2 记为每单位 16 位、宽按 2 对齐的非块压缩格式 [参考: mesa/src/mesa-26.0.8/subprojects/DirectX-Headers-1.0/src/d3dx12_property_format_table.cpp:777]，足迹的 `PhysicalWidth`（与虚拟布局的 `VirtualWidth`）、方框的左右与 `DstX` 都按像素给出；开发板实测 1280×736 的 YUY2 纹理读回时运行时交 `layout=1 format=107 physical=1280x736x1 pitch=2560 slice=1884160`。驱动建的图像是平面 0 的取样别名 `R8G8B8A8_UNORM`，一个纹素是一对像素（`Y0 Cb Y1 Cr`），宽是像素宽的一半（见[视频资源](../../../video/d3d12-video/resources/README.md)），块几何与子资源尺寸都按别名回答。`d3d12_tcopy_packed_prepare` 在解足迹与出计划之前把三者换成别名纹素：足迹的格式换成别名格式、宽除以每纹素的像素数（YUY2 为 2，取公共层平面 0 的宽除数，向上取整），方框左右与 `DstX` 同样相除，其余字段不变。别名格式的块是 1×1，`Physical*` 按块读与按纹素读结果相同。纹理到缓冲、缓冲到纹理按纹理格式换算；纹理之间方框按源格式、目的坐标按目的格式换算。像素坐标不是 2 的倍数时写 `packed 4:2:2 alignment` 跳过：半个纹素拷不出来。方框的左右有一边为负时方框与 `DstX` 都不换算、仍按像素交给方框计划，由它按负坐标拒绝，拒绝行里两者是同一单位；足迹仍然换算。不换算时 1280 个像素被当作 1280 个 4 字节纹素，行距 2560 容不下一行，按 `pitch` 跳过，读回缓冲保持原值。

## 足迹的换算

**子资源**。子资源下标按 `mip + 层 × MipLevels + 平面 × MipLevels × 层数` 拆成平面、mip 与层；三维纹理的层数是 1，平面 1 是带模板深度格式的模板平面。mip 尺寸按描述的宽高深逐级右移，最少为 1；一维纹理的高度为 1，二维与二维数组的深度为 1。

**aspect**。两个平面的深度模板族（`D24_UNORM_S8_UINT`、`D32_FLOAT_S8X24_UINT`）平面 0 取深度、平面 1 取模板；单平面时带深度模板标志的纹理取深度，其余取颜色。

mip 级数（`MipLevels` 为 0 时按完整链）取纹理规则的 `d3d12_texture_rules_mip_levels`（纹理模块各处共用的一份）；mip 尺寸与平面的 aspect 是 `d3d12_tcopy_rules.h` 的 `d3d12_tcopy_mip_extent` 与 `d3d12_tcopy_plane_aspect`。纹理拷贝的三种计划与 `pfnResourceCopy` 的两个纹理整拷（[缓冲拷贝](../../commands/buffer-copy/design.md)）共用这三个函数。

以下"方框""行距""片步长""缓冲起点""对齐""末字节"几段写纹理到缓冲；缓冲到纹理与纹理之间的不同之处见其后两节。

**方框**。源方框为空表示整个 mip。方框按块对齐：起点向下取整到块边界，终点向上取整后裁到 mip 尺寸，因此 BC 格式在 mip 边缘可以不满一块。方框为空（右不大于左、下不大于上或后不大于前）与负坐标、越过 mip 的方框写原因跳过。

**行距**。`bufferRowLength` 按纹素计：

```
bufferRowLength = 行距 ÷ 块字节数 × 块宽
```

`bufferImageHeight` 是足迹高度按块高向上取整（按行计）。行距能被块字节数整除时一次拷贝覆盖整个方框。

**片步长**。方框深度大于 1 时片步长只用 DDI 足迹的 `SlicePitch`，片距至少容纳足迹的块行（否则按 `pitch` 原因跳过）：

- `SlicePitch` 能被行距整除：`bufferImageHeight = SlicePitch ÷ 行距 × 块高`，Vulkan 由它推出的片步长等于 `SlicePitch`，一次拷贝。
- 不能整除：按片拆段，每段一片，缓冲偏移加片号 × `SlicePitch`，图像 z 是方框 z 加片号、深度为 1，两个步长不变。

API 的足迹没有片距，vkd3d-proton 的片步长是行距乘块行数 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9588-9590]；DDI 的两种足迹另给 `SlicePitch` [SDK: um/d3d12umddi.h:1546-1566]。两者相等时结果与 vkd3d-proton 相同。开发板实测的二维足迹 `SlicePitch` 等于行距乘块行数（BC1 64×64 是 256 × 16 = 4096，60×60 的 mip 1 是 256 × 8 = 2048）；三维足迹还没有实收值，计划行写出 `pitch` 与 `slice` 供核对。

行距不能被块字节数整除时按块行拆成多段：每段一行（块行）、`bufferRowLength` 与 `bufferImageHeight` 写 0（紧凑）、缓冲偏移按行距递增。三维纹理按（片, 行）展开：段数是方框深度乘每片行数，每段的图像 z 是方框 z 加片号、深度为 1，缓冲偏移再加片号乘片距。例如 12 字节纹素的 `R32G32B32_FLOAT`，一行 65 纹素是 780 字节，按 256 字节对齐后行距 1024，1024 不能被 12 整除，拆成四段。依据是 D3D12 的足迹只有行距与图像高度两个步长 [SDK: um/d3d12umddi.h:1546-1554]；PanVK 的 `CmdCopyImageToBuffer2` 是否接受每段一行的区域还没有开发板实测，上板时核对。

**缓冲起点**，与 vkd3d-proton 的 `vkd3d_format_get_data_offset` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:6639-6646]：

```
起点 = 足迹起点
     + DstZ × 片距
     + (DstY ÷ 块高) × 行距
     + (DstX ÷ 块宽) × 块字节数
```

源方框不计入缓冲起点，只进图像偏移。目的区域（`DstX`、`DstY`、`DstZ` 加拷贝大小）须落在足迹的虚拟尺寸之内，越出时写 `box range` 跳过，与缓冲到纹理按足迹尺寸核源方框同一口径。按块行拆段时第 i 段（片 `s = i ÷ 每片行数`、行 `r = i 余 每片行数`）的缓冲起点再加 `s × 片距 + r × 行距`，图像 y 加 `r × 块高`，图像 z 是方框 z 加 `s`、深度为 1，高度取剩余行数与块高的较小者。

**对齐**。缓冲起点、按段递增的行距与片距须是块字节数最低置位的倍数，深度与模板面至少 4 字节；资源在堆的 `VkBuffer` 里的起点按同一对齐核对。约定与依据见 [design.md](design.md) 的"缓冲一侧的对齐"。

**末字节**。目的缓冲的区间在录制前核对，末字节不超过资源的分配大小：

```
末字节 = 起点 + (深度 − 1) × 片距 + (块行数 − 1) × 行距 + 一行块的字节数
块行数 = 图像高度按块高向上取整 ÷ 块高
```

整段、按片与按块行三种展开的片步长都是片距、行步长都是行距，末字节相同。块高为 4 的 BC 格式一行块覆盖 4 行纹素：BC1 16×16、行距 256 的末字节是 `3 × 256 + 4 × 8 = 800`。块行数的口径与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9611-9613]。

## 缓冲到纹理

计划函数是 `d3d12_tcopy_plan_buffer_to_image`。与纹理到缓冲的不同之处：

- 源方框是源足迹内按纹素计的区域，为空表示整个足迹（虚拟尺寸）；按块对齐后裁在足迹之内，越出足迹写 `box range` 跳过。
- 缓冲起点是方框起点在足迹里的偏移：`足迹起点 + front × 片距 + (top ÷ 块高) × 行距 + (left ÷ 块宽) × 块字节数`。
- 图像偏移取 `DstX`、`DstY`、`DstZ`，须落在目的 mip 之内，且是纹理格式块宽、块高的倍数（Vulkan 的 `imageOffset` 要求）；不满足写 `box range` 跳过。
- 块几何的换算，与 vkd3d-proton 的 `convert_block_geometry` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9507-9576]：D3D12 按足迹格式的纹素描述缓冲，Vulkan 按目的图像的纹素描述。足迹格式与纹理格式块字节数相同而块宽高不同时（例如 `R32G32_UINT` 足迹到 `BC1` 纹理），行长与片高按纹理格式的块宽高计（块数与行距不变），源方框的大小按块数乘纹理格式的块宽高。`R32G32_UINT` 16×16、行距 256 到 `BC1` 64×64 的计划是行长 128、片高 64、大小 64×64。块字节数不同时不换算。
- 图像大小取方框大小与"mip 尺寸减图像偏移"两者的较小者，因此块压缩格式在 mip 边缘可以不满一块；例如 BC1 64×64 的 mip 5（2×2）收一个 16×16 块的足迹，大小是 2×2，读一个块的 8 字节。
- 行距、片步长、按段拆分、对齐与末字节的算法与纹理到缓冲相同（两者共用 `d3d12_tcopy_plan_buffer_side`），末字节核对的是源缓冲的分配大小。

经后端表的 `cmd_copy_buffer_to_image` 录一次。

## 纹理到纹理

计划函数是 `d3d12_tcopy_plan_image_to_image`，按 vkd3d-proton 的 `vk_image_copy_from_d3d12` 全部按块换算：

- 格式相容的判定是 `d3d12_tcopy_rules.h` 的 `d3d12_tcopy_formats_copyable`，`pfnResourceCopy` 的两个纹理整拷逐平面调同一个函数（[缓冲拷贝](../../commands/buffer-copy/design.md)的"整资源拷贝"）。两端平面的 aspect 相同而块字节数不同时写 `format mismatch` 跳过，同 vkd3d-proton [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:10338-10345]。块字节数取 `d3d12_texture_rules_block_geometry`（带深度模板标志的取深度模板口径）。
- 深度或模板平面与颜色之间（两端 aspect 不同）：`vkCmdCopyImage2` 要求两端 aspect 相同（VUID-vkCmdCopyImage2-srcImage-01551），启用 `maintenance8` 之后放宽到 Vulkan 的相容名单 [参考: ext-src/vulkan-docs/chapters/formats.adoc:1546-1573]（VUID-vkCmdCopyImage2-srcSubresource-10211 与 -10212 [参考: ext-src/vulkan-docs/chapters/commonvalidity/copy_image_common.adoc:138-151]）。内部设备启用 `maintenance8`（[设备模式](../../backend/device-mode/design.md)的"启用特性"第 20 项），前端录纹理之间的拷贝时经后端表的 `gfx_caps` 取这一项。下表的组合按位拷贝，不再比块字节数；两端格式都按建图像用的资源格式判（`d3d12_format_resource_pipe`，深度一侧带深度模板标志），因此 `R32_TYPELESS`、`R16_TYPELESS`、`R8_TYPELESS` 的颜色资源按族内代表（`R32_FLOAT`、`R16_UNORM`、`R8_UNORM`）判。函数是 `d3d12_tcopy_rules.h` 的 `d3d12_tcopy_zs_color_compatible`。

  | 深度一侧（资源格式与平面） | 颜色一侧（资源格式） |
  |---|---|
  | `D32_FLOAT`、`R32_TYPELESS`（带深度模板标志）、`D32_FLOAT_S8X24_UINT` 与 `R32G8X24_TYPELESS` 的平面 0 | `R32_FLOAT`、`R32_UINT`、`R32_SINT` |
  | `D24_UNORM_S8_UINT` 与 `R24G8_TYPELESS` 的平面 0 | `R32_FLOAT`、`R32_UINT`、`R32_SINT` |
  | `D16_UNORM`、`R16_TYPELESS`（带深度模板标志） | `R16_FLOAT`、`R16_UNORM`、`R16_SNORM`、`R16_UINT`、`R16_SINT` |
  | `D24_UNORM_S8_UINT`、`D32_FLOAT_S8X24_UINT` 及两族母格式的平面 1（模板） | `R8_UINT`、`R8_SINT`、`R8_UNORM`、`R8_SNORM` |

  24 位深度的位布局：PanVK 在 v9 起把 D24S8 分成深度与模板两个平面，深度平面是 Z24X8（AFBC 时是紧排的 Z24），拷贝经 vk_meta 按深度平面的三个字节读写（`panvk_meta.h` 的 `panvk_meta_copy_get_image_properties`），拷到 R32 时深度落在低 24 位、高 8 位不确定，与 Vulkan 对 D24 深度数据的约定相同。名单之外的组合（例如 D32 与 R16 族、模板平面与 R32 族）、深度与模板平面之间（VUID-vkCmdCopyImage2-pRegions-12201），以及 `maintenance8` 没有启用（`gfx_caps` 取不到时同样按没有启用）时写 `aspect mismatch` 跳过，原因行写出两端格式、子资源、aspect 与 `maintenance8` 的取值。D3D12 允许的深度模板与颜色互拷组合都在上表里：vkd3d-proton 在启用 `maintenance8` 时对一端深度模板、一端颜色的组合一律录拷贝命令，不另做筛选 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9781-9836]，它的交叉测试（也在原生 D3D12 上运行）用到的组合都在上表之内 [参考: ext-src/vkd3d-proton/tests/d3d12_copy.c:80-104, 344-367]。微软的两页文档给出规则：两端格式"identical or from the same type group"，深度模板资源"as either a source or a destination"，深度与模板平面是分开的子资源 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-copytextureregion；https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-copyresource]；两页都没有逐项列出深度、模板平面各属于哪个颜色类型组，这一层按上面 vkd3d-proton 的交叉测试。名单之外的组合跨了 D3D12 的格式组，是应用的错误，按原因跳过即是最终行为。`maintenance8` 没有启用时跳过的才是 D3D12 合法的组合（vkd3d-proton 在这一情形改用着色器拷贝）；PanVK 报告 `maintenance8`，内部设备照报告启用，这一支现在走不到。
- 电脑上的单测：规则单测（`tests/d3d12_tcopy_rules_test.c`）对 `d3d12_tcopy_formats_copyable` 核对 aspect 相同时块字节数相同与不同、D32 与 R32_FLOAT 两个方向、D16 到 R32_UINT（名单外）与 `maintenance8` 为假；对计划函数逐项核对 D32 与 R32_FLOAT 两个方向、R32_TYPELESS 到 D32、D16 到 R16_UINT、D24S8 深度平面到 R32_UINT、模板平面与 R8_UINT 两个方向可拷，D32 到 R16、模板平面到 R32_UINT、模板平面到 D32 深度与 `maintenance8` 为假时跳过；命令一侧（`D12-DRAW-TCOPY`，`tests/d3d12_cmd_tcopy_test.c`）核对 D32 与 R32_FLOAT 互拷各录一个区域、两端 aspect 是深度与颜色，以及模板平面到 R32_FLOAT、`maintenance8` 为假时写原因行不录命令。
- 两端的子资源各自展开成 mip、层与 aspect；源方框为空表示整个源子资源，方框为空写 `box empty`、负坐标写 `box range`。
- 目的偏移与源方框起点各除以自己的块宽高；源一侧的块数取"mip 块数减源起点"与方框块数的较小者，再与"目的 mip 块数减目的起点"取较小者；任一维为 0 写 `box empty` 跳过。
- 交出的偏移是块数乘各自的块宽高；大小是块数乘源的块宽高，再裁到源 mip 尺寸减源偏移。Vulkan 的大小按源纹素计，块压缩与非压缩格式之间按块对应：BC1 64×64 拷到 `R32G32_UINT` 16×16 的大小是 64×64。

经后端表的 `cmd_copy_image` 录一个区域，两端各一层。同一子资源的源与目的重叠时照录（vkd3d-proton 同样照录，只在屏障上另作处理）。

## 与两方的接口

| 接口 | 所在 | 用途 |
|---|---|---|
| `d3d12_cmd_list_recording_target` | `d3d12_cmd_list_state.c` | 按转换表核对录制态，交出设备与当前命令缓冲；回真之前结束开着的渲染通道 |
| `d3d12_resource_is_created`、`d3d12_resource_desc`、`d3d12_resource_backend_buffer`、`d3d12_resource_size` | `d3d12_resource.h` | 核对两端资源、取描述、后端缓冲与分配大小 |
| `d3d12_texture_rules_block_geometry`、`d3d12_texture_rules_mip_levels`、`d3d12_texture_rules_layer_count`、`d3d12_format_plane_count` | `d3d12_texture_rules.h`、`d3d12_format.h` | 块几何、mip 级数、层数与平面数 |
| `d3d12_layout_rules_subresource_split` | `d3d12_layout_rules.h` | 子资源下标拆成平面、mip 与层 |
| 后端表 `cmd_copy_image_to_buffer`、`cmd_copy_buffer_to_image`、`cmd_copy_image` | `d3d12_cmd_backend.h`"绘制"一节 | 一次交图像、缓冲（或两张图像）、区域个数与区域数组；区域按前端换算好的取值原样录 |

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。成功的录制只在详细开关下写一行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCopyTextureRegion: command list <地址>: Dst layout=<n> pLayout=<地址> offset=<n> x=<n> y=<n> z=<n>; Src layout=<n> pLayout=<地址> offset=<n>; box=<地址>` | 第一次调用的原始字段 | 第一次；供开发板核对足迹的单位 |
| `pfnCopyTextureRegion: command list <地址>: <destination/source> footprint layout=<n> format=<n> block=<w>x<h>/<字节> physical=<w>x<h>x<d> blocks=<w>x<h>x<d> virtual=<w>x<h>x<d> pitch=<n> slice=<n> start=<n> dst=<x>,<y>,<z>; subresource=<n> aspect=0x<位> mip=<n> layer=<n>; image box=<x>,<y>,<z> <w>x<h>x<d>; row_length=<n> image_height=<n> offset=<n> segments=<n> split_rows=<0/1> split_slices=<0/1>` | 解析后的足迹与计划；`physical` 是 DDI 交来的 `Physical*` 原值（纹素），`blocks` 是换算后的块数与片数；`destination` 是纹理到缓冲，`source` 是缓冲到纹理 | 两个方向各自的二维足迹（物理深度 1）与三维足迹（物理深度大于 1）各写第一次，四类用不同的原因键；供开发板核对按行拆段与 `slice` 是否等于 `pitch` 乘块行数 |
| `pfnCopyTextureRegion: command list <地址>: <原因>: layout=<n> format=<n> physical=<w>x<h>x<d> blocks=<w>x<h>x<d> virtual=<w>x<h>x<d> pitch=<n> slice=<n> start=<n> dst=<x>,<y>,<z>; texture=<w>x<h>x<d> mips=<n>; subresource=<n>; box=<地址> (<l>,<t>,<f>)-(<r>,<b>,<k>)<单位说明>, the copy is skipped` | 足迹或计划的拒绝。足迹、`dst` 与方框是交给解足迹与计划的值；YUY2 换算过任一项时 `<单位说明>` 为 ` (packed 4:2:2, <n> pixel(s) per texel: footprint in <image texels/pixels>, original format=<n> width=<n> pixels; dst x in <image texels/pixels>; box x in <image texels/pixels>)`，`original` 一段只在足迹换算过时写，是运行时交来的格式与像素宽；没有换算时 `<单位说明>` 为空 | 第一次；原因键见下 |
| `pfnCopyTextureRegion: command list <地址>: Dst=<地址> Src=<地址>, a placement is NULL, the copy is skipped` | 放置为空 | 第一次 |
| `pfnCopyTextureRegion: command list <地址>: packed 4:2:2 copy converted from pixels to image texels: footprint format=<n> layout=<n> <width divided/unchanged>, DstX=<像素>-><纹素>, box left/right=<l>/<r>-><l>/<r>` | YUY2 的足迹、方框与坐标已换成别名纹素 | 第一次；供开发板核对换算前后的宽 |
| `pfnCopyTextureRegion: command list <地址>: packed 4:2:2 copy: DstX=<n> (format=<n>, <n> pixel(s) per texel), box=<地址> left=<n> right=<n> (format=<n>, <n> pixel(s) per texel): an x coordinate is not a multiple of the pixels per texel, the copy is skipped` | YUY2 的像素坐标不是 2 的倍数 | 第一次 |
| `pfnCopyTextureRegion: command list <地址>: packed 4:2:2 copy: null argument (coords=<地址>, out=<地址>, box format=<n>, coords format=<n>, footprint format=<n>), the copy is skipped` | 像素换算缺参数（目的坐标或结果为空） | 第一次 |
| `pfnCopyTextureRegion: command list <地址>: source layout=<n> and destination layout=<n>: a copy needs SELECT_SUBRESOURCE (0x40) on one side and a pitched buffer footprint (1 or 2) or SELECT_SUBRESOURCE on the other, the copy is skipped` | 两端都是缓冲足迹或有表外布局 | 每种布局组合各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> resource <地址> is not a created texture, the copy is skipped` | 纹理一侧的资源没建出 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> resource <地址> type=<n> is not a texture, the copy is skipped` | 纹理一侧不是纹理 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> texture <地址> has no backend image, the copy is skipped` | 纹理没有后端图像 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> subresource=<n> exceeds the 32-bit subresource index, the copy is skipped` | 子资源下标超过 32 位 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> resource <地址> is not a created buffer, the copy is skipped` | 缓冲一侧的资源没建出 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> resource <地址> type=<n> is not a buffer, the copy is skipped` | 缓冲一侧不是缓冲 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> buffer <地址> has no backend buffer, the copy is skipped` | 缓冲没有后端缓冲 | 两侧各写第一次 |
| `pfnCopyTextureRegion: command list <地址>: <source/destination> buffer <地址> starts at offset=<n> in the heap buffer, not a multiple of the copy alignment=<n>, the copy is skipped` | 资源在堆的 `VkBuffer` 里的起点不满足拷贝的对齐 | 第一次 |
| `pfnCopyTextureRegion: command list <地址>: the copy ends at offset=<n>, beyond the <source/destination> buffer size=<n> (start=<n>, row pitch=<n>, slice pitch=<n>, segments=<n>), the copy is skipped` | 缓冲区间不够 | 第一次 |
| `pfnCopyTextureRegion: command list <地址>: <原因>: texture to texture: source <地址> format=<n> subresource=<n> aspects=0x<位>, destination <地址> format=<n> subresource=<n> aspects=0x<位>, maintenance8=<0/1>, dst=<x>,<y>,<z>, box=<地址> (<l>,<t>,<f>)-(<r>,<b>,<k>), the copy is skipped` | 纹理之间的计划拒绝 | 第一次；原因键见下 |
| `pfnCopyTextureRegion: command list <地址>: cannot allocate <n> copy region(s), the copy is skipped` | 区域数组分配失败 | 第一次 |
| `pfnCopyTextureRegion: command list <地址>: this build has no command copy <image to buffer/buffer to image> backend, the copy is not recorded`；纹理之间：`... this build has no command copy image backend, the copy is not recorded` | 后端缺失 | 第一次；进入出错态并报一次 |
| `pfnCopyTextureRegion: command list <地址>: backend cmd_copy_<image_to_buffer/buffer_to_image> returned HRESULT 0x<码> (image <地址>, buffer <地址>, regions=<n>), the copy is not recorded`；纹理之间：`... backend cmd_copy_image returned HRESULT 0x<码> (source image <地址>, destination image <地址>), the copy is not recorded` | 后端失败 | 第一次；进入出错态并报一次 |
| 详细开关：`pfnCopyTextureRegion: command list <地址>: copied <n> region(s) <image to buffer/buffer to image>: image <地址>, buffer <地址>, first offset=<n>, row length=<n>, image height=<n>, extent=<w>x<h>x<d>`；纹理之间：`... copied texture <地址> subresource <n> to texture <地址> subresource <n>: src=<x>,<y>,<z> dst=<x>,<y>,<z> extent=<w>x<h>x<d>` | 录制成功 | 每次详细开关下 |

原因键：`layout`、`layout data`、`format`、`dimension`、`pitch`、`subresource`、`box empty`、`box range`、`overflow`、`alignment`、`format mismatch`、`aspect mismatch`、`null argument`。汇总行写成 `pfnCopyTextureRegion:<原因键>`。

## 不收的组合

两端都是缓冲足迹（布局 1、2）的组合与表外布局写原因跳过；两条缓冲之间的拷贝走 `pfnCopyBufferRegion`。两个纹理的整资源拷贝（`ResourceCopy`）由[缓冲拷贝与立即写入](../../commands/buffer-copy/design.md)经后端表的 `cmd_copy_image` 完成。
