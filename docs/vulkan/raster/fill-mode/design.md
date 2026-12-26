# 线框与点填充的设计

本文件写多边形模式几何着色器的键与生成、屏幕朝向的算式、按剔除状态的丢弃、深度偏移、线与点的输出（缺省的线带与对照的线段列表）、线的顶点序、带与列表的线框像素差别、朝向占的固定槽、绘制时的选路与五项诊断，以及片元着色器的朝向开关。

术语与代码位置见 [线框与点填充](README.md)（`VK-RAST-FILL`）。以下文件除写明 `src/poly/` 的以外，都指 `mesa/src/mesa-26.0.8/src/panfrost/` 下：`vulkan/panvk_polygon_mode_gs.c`、`vulkan/panvk_polygon_mode_gs.h`、`vulkan/panvk_shader.h`、`vulkan/panvk_vX_shader.c`、`vulkan/panvk_vX_cmd_draw.c`、`vulkan/csf/panvk_vX_cmd_gs.c`、`vulkan/csf/panvk_vX_cmd_draw.c`、`vulkan/panvk_vX_device.c`、`compiler/bifrost/bifrost_compile.c`。

## 概述

v10 的图元描述符只有 `Draw mode` 一个字段，取值是拓扑（点、线、三角形），没有填充模式；DCD 里也没有对应字段（`genxml/v10.xml`）。线框与点填充因此走计算路径：把顶点着色器运行成计算，再由 rast 画，几何着色器在这两步之间改图元。生成机制与键的缓存方式照直通几何着色器（生成、按键缓存、第一次遇到才编，见[几何、细分与流输出](../../gs-tess-so/README.md)的"直通几何着色器"一节），文件另做一份：`panvk_polygon_mode_gs.c`。

四个微模块的分工：

- 多边形模式几何着色器（`VK-RAST-FILL-GS`）生成计算段与 rast 段的程序。
- 朝向槽与固定槽（`VK-RAST-FILL-SLOT`）让朝向在顶点、几何、片元三个阶段落到同一个槽。
- 绘制时的选路与输出图元（`VK-RAST-FILL-DRAW`）决定什么时候绑、按什么图元画。
- 片元朝向开关（`VK-RAST-FILL-FS`）让 `gl_FrontFacing` 读到自己算的朝向。

## VK-RAST-FILL-GS 多边形模式几何着色器

### 键

键有六项，改动任何一项都编一份新的（`panvk_polygon_mode_gs_key_init`、`panvk_polygon_mode_gs_key_set_xfb`）：

| 键里的项 | 决定什么 |
|---|---|
| 输入图元 | 只允许三角形类（分解后是 `MESA_PRIM_TRIANGLES`）；条带与扇形由 poly 的输入拓扑分流拆成逐图元的三个顶点 |
| 顶点阶段的输出位 | 把哪些输出按原样移动到输出顶点上 |
| 模式 | `VK_POLYGON_MODE_POINT` 为 true、`VK_POLYGON_MODE_LINE` 为 false |
| 裁剪距离个数 | 距离槽移动的分量数 |
| 剔除距离个数 | 与裁剪距离同一段搬法；两项合计不超过报名的 8 |
| 流输出信息与各缓冲步长 | 顶点或域着色器带流输出时有，由这个几何着色器按原三角形捕获（见"输出"一节的"带流输出"）。键随输出个数变长；没有流输出时哈希与比较只算到输入图元为止，键的字节与没有这一项时相同 |

`cullMode`、`frontFace` 与深度偏移的三个因子不进键：它们是动态状态，运行时由 sysval 控制，一个键同时服务四种剔除模式、两种正面方向与任意的深度偏移取值。应用的输入拓扑（列表、带、扇）、图元号、provoking vertex 约定与图元重启的对调标志同样不进键，线模式在运行时读它们定线带的顶点序（见"线带的顶点序"一节）。

### 屏幕朝向的算式

几何着色器按裁剪坐标算屏幕空间的有向面积，不除 w（顶点可以在近平面后面，除了会出 NaN）（`screen_area_sign`）：

```
D            = (x1·w0 - x0·w1)·(y2·w0 - y0·w2) - (y1·w0 - y0·w1)·(x2·w0 - x0·w2)
有向面积符号 = sign(D) · sign(w1)·sign(w2) · sign(sx·sy)
```

屏幕坐标是"缩放 × 裁剪坐标 / w + 偏移"，代数展开后偏移消掉、缩放变成乘积、`w0²` 为正，得到上式。帧缓冲坐标 y 向下，屏幕上逆时针的有向面积小于 0；正面方向取 `VK_FRONT_FACE_COUNTER_CLOCKWISE` 时逆时针是正面，取 `VK_FRONT_FACE_CLOCKWISE` 时反过来。

视口缩放的正负按第一个顶点的视口号取：应用打开 `multiViewport` 时读视口数组（地址与个数在图形 sysval 里，越界按 0 号视口），没打开时读视口 0 的缩放 sysval（`viewport_xy_sign`）。按第一个顶点的视口号取、不逐顶点取，这是本模块做法的一部分；每个视口 y 方向不同又要逐顶点取的情形做不到。

三个 w 都为正的三角形（整个在眼前），这条算式与硬件按变换后坐标算的朝向一致。w 有正有负的三角形（跨近平面）按未裁剪投影的绕向算：剔除与朝向输出用的是同一个值，两者自洽；硬件自己的朝向不用（见下文"输出"）。

### 剔除

剔除在几何着色器里做，不用硬件的剔除位：线框与点填充时送 rast 的图元已经是线与点，硬件的朝向与剔除对线与点不起作用。`cullMode`（`VkCullModeFlags`）与正面方向（正面方向取 `VK_FRONT_FACE_COUNTER_CLOCKWISE` 时 1，取 `VK_FRONT_FACE_CLOCKWISE` 时 0）放在图形 sysval 的 `polygon_mode` 组里（`panvk_shader.h`）。几何着色器按"正面判 FRONT 位（1）、背面判 BACK 位（2）"取与，非 0 就丢弃本图元，四种剔除模式（`NONE`、`FRONT`、`BACK`、`FRONT_AND_BACK`）都覆盖。绑定多边形模式 GS 时 DCD 的 `cull_front_face`/`cull_back_face` 都写 0（`panvk_polygon_mode_hw_cull_face`），避免同一图元再被硬件剔一次；GS 脏位会触发这两字段重写，其它绘制仍按应用状态填（`csf/panvk_vX_cmd_draw.c`）。

三角形带与扇的绕向在几何着色器之前已经处理：poly 的输入拓扑分流把带拆成逐图元的三个顶点时，奇数号三角形的顶点序换成 `(i, i+2, i+1)`（provoking vertex 取第一个时）或 `(i+1, i, i+2)`（取最后一个时），两种都保持绕向（`src/poly/cl/geometry.cl` 的 `poly_vertex_id_for_tri_class`）。几何着色器读到的三个顶点因此总是按原三角形的绕向排列，朝向算式不区分列表、带与扇。朝向、剔除与深度偏移都按读到的这个顶点序计算；线模式输出线带时另按应用给出的顶点序排（见下文"线带的顶点序"）。

### 深度偏移

硬件的深度偏移（`DEPTH_STENCIL` 描述符的 `depth_bias_enable`、`depth_units`、`depth_factor`、`depth_bias_clamp`）对点图元不起作用（开发板实测：只写这个描述符时，点填充下深度 0.18、偏移 -700 × 2^-16 的点盖不住先画的深度 0.17 的点，深度比较是 `less`）；对线图元是否起作用没有单独测过。线框与点填充送 rast 的图元是线带与点，偏移因此不交给硬件，由几何着色器按原三角形算好，加在输出顶点的深度上。

偏移的算式照规范（`depth_bias_offset`）：

```
o = m × depthBiasSlopeFactor + r × depthBiasConstantFactor
depthBiasClamp 大于 0 时 o 不超过它，小于 0 时 o 不低于它，等于 0 时不夹
```

- `m` 是原三角形窗口深度对窗口 x、y 的偏导数绝对值的较大者（规范允许的近似）。三个顶点的窗口坐标是"缩放 × 裁剪坐标 / w"（视口偏移不进偏导数），偏导数由两条边解 2×2 线性方程组得到。点与线图元自己没有斜率，按原三角形的斜率算；同一图元的每个输出顶点加同一个 `o`，线上各点的深度仍落在偏移后的三角形平面上。三角形退化或有顶点在 w = 0 上时偏导数不是有限值，`m` 按 0 处理。
- `r` 是深度附件的最小可分辨差。定点深度（16 位、24 位 UNORM）是 2^-位数，驱动填 sysval 时把它乘进常量项；浮点深度（D32F）是 2^(e - 23)，`e` 是三个顶点里最大窗口深度的指数，逐图元不同，由几何着色器按位形算（`panvk_polygon_mode_depth_bias_init`）。PanVK 只报 `VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORMAT_EXT` 一种表示，`r` 只有按附件格式这一种取法。
- 没开深度偏移、没有深度附件时四个参数全 0，`o` 是 0，位置的 z 按原样搬，位形与输入相同。

加到顶点上的方式（`biased_position`）：硬件对位置做透视除法与视口变换，窗口深度 = 缩放 z × (z / w) + 偏移 z，窗口深度加 `o` 因此等于裁剪坐标的 z 加 `(o / 缩放 z) × w`。这是裁剪坐标上的线性变换，不除 w，顶点在眼后时同样成立。规范里深度偏移在裁剪之后，不会让片元被近、远平面裁掉；这里偏移加在裁剪之前的坐标上，原来在裁剪体深度范围内的顶点（w 大于 0 且 `ndc_min × w ≤ z ≤ w`）偏移后仍夹在这个范围内，免得片元因偏移被裁掉。`ndc_min` 在 `depthClipNegativeOneToOne` 打开时是 -1，否则是 0。

视口参数（缩放的三个分量与偏移的 z）与朝向算式用的是同一份读取（`load_viewport_params`）：应用打开 `multiViewport` 时按第一个顶点的视口号读视口数组，没打开时读视口 0 的 sysval。

参数放在图形 sysval 的 `polygon_mode_depth_bias` 组里（`panvk_shader.h`）：常量项、斜率因子、夹持值、"浮点深度"标志与 `ndc_min`。绑定多边形模式 GS 的绘制上，`DEPTH_STENCIL` 描述符的 `depth_bias_enable` 写 0（`panvk_polygon_mode_hw_depth_bias`），偏移只有几何着色器这一处；GS 脏位会触发这个描述符重写，其它绘制仍按应用状态开（`csf/panvk_vX_cmd_draw.c` 的 `prepare_ds`）。

### 输出

被剔除的图元一个顶点都不发（带流输出时例外，见本节末条）。没被剔除的图元：

- `VK_POLYGON_MODE_LINE`，缺省：一条线带 `v0 v1 v2 v0`，输出图元是 `MESA_PRIM_LINE_STRIP`、4 个输出顶点，poly 在每个图元之后写一个重启值。`v0 v1 v2` 是应用给出的顶点序，见下一节。
- `VK_POLYGON_MODE_LINE`，`PANVK_DEBUG` 含 `polygon_mode_line_list` 时（对照做法）：三条独立的线段 `v0 v1`、`v1 v2`、`v2 v0`，输出图元是 `MESA_PRIM_LINES`、6 个输出顶点。这一位进键（`panvk_polygon_mode_gs_key` 的 `line_list`），两种做法的着色器在设备级缓存里分开编。线段列表只用于开发板上的对照：它没有消除下文"线框的像素：三角形带与三角形列表的差别"一节的偏差。
- 两种线模式的三条边、每条边的方向与每条边的 provoking vertex 相同：线带的第 i 段与线段列表的第 i 条线段都是"第 i 个顶点到第 i + 1 个顶点"，provoking vertex 取第一个时是起点，取最后一个时是终点。每个输出顶点取三角形的哪个顶点由 `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_gs_output_corner` 一处给出（线段列表 `0 1 1 2 2 0`，线带 `0 1 2 0`）。
- `VK_POLYGON_MODE_POINT`：3 个点，按读到的顶点序输出，输出图元是 `MESA_PRIM_POINTS`，点大小写 1.0（PanVK 报 `polygonModePointSize = false`，点大小不取顶点段写的值），因此应用写的点大小不搬。
- 每个输出顶点带对应输入顶点的全部输出：一般 varying 按 vec4 移动，层号、视口号、点大小按单分量移动，裁剪与剔除距离按四个 vec4 槽（17～20）移动，分量数按个数截断（`move_outputs`）。位置单独写：x、y、w 按原样，z 加上面一节的深度偏移。
- 剔除距离按原三角形判："If the cull distance for any enabled cull half-space is negative for all of the vertices of the primitive under consideration, the primitive is discarded." [参考: ext-src\vulkan-docs\chapters\vertexpostproc.adoc:920-922]。多边形模式在剔除之后生效，这里的图元是三角形。几何着色器读三个输入顶点的剔除插值量（[裁剪与剔除距离](../clip-cull/design.md)里顶点或域着色器另写的两个槽），某个剔除距离在三个顶点上都小于 0 时与背面剔除一样整块丢弃（`tri_cull_distance_culled`，纯函数 `panvk_polygon_mode_tri_cull_distance_culled`）；输出顶点的剔除插值量写成 1.0（`store_cull_inside_ones`），片元着色器不再按换出的线段或点的端点丢弃。不这样做时，两个端点在外、第三个顶点在内的边整条被丢掉。剔除距离的原值照样搬，片元着色器读 `gl_CullDistance` 得到的是应用写的值。应用几何着色器的多边形模式变体用同一份代码。
- 平直着色（`Flat`）的输出在换出的每条边、每个点上都取原三角形 provoking 顶点的值（"The output values assigned are those of the provoking vertex of the primitive." [参考: ext-src\vulkan-docs\chapters\vertexpostproc.adoc:735-738]）。哪些槽平直由片元着色器定，绘制时片元着色器的平直输入槽掩码经 `poly_geometry_params::flat_outputs` 交给几何着色器，每个槽运行时选源顶点：平直槽取 provoking 顶点（取第一个时第 0 个、取最后一个时第 2 个输入顶点），其余槽取输出顶点自己的顶点（`move_outputs`，纯函数 `panvk_polygon_mode_flat_corner`）。掩码的来源与序列化见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md#应用几何着色器的多边形模式变体)的"平直输出"。
- 带邻接的三角形（`TRIANGLE_LIST_WITH_ADJACENCY`、`TRIANGLE_STRIP_WITH_ADJACENCY`）：键的输入图元是 `MESA_PRIM_TRIANGLES_ADJACENCY`，每图元 6 个输入顶点，三角形是第 0、2、4 个（"A triangle primitive is described by the first, third, and fifth vertices of the total primitive" [参考: ext-src\vulkan-docs\chapters\drawing.adoc:673-675、:729-731]），朝向、剔除、深度偏移、输出与平直输出都只用这三个（`panvk_polygon_mode_corner_input`）；provoking 顶点是第 0 个或第 4 个（同文件:687、:694、:746）。条带邻接由 poly 按规范的顶点表排好输入次序（`poly_vertex_id_for_tri_strip_adj`），线带按读到的次序输出，不做三角形带那样的换回。
- 带流输出（没有应用几何着色器，顶点或域着色器带流输出信息）：流输出在光栅化之前，捕获的是原三角形，每图元 3 个顶点；多边形模式只影响最后的光栅化（primsrast.adoc:3642-3644）。键带流输出信息时这个几何着色器同时管捕获，不再绑直通几何着色器：被剔除的三角形照样发出，位置的 w 写 NaN，硬件不画；三个顶点按读到的输入次序发出（即流输出的次序，与直通几何着色器捕获的相同），线带不做下一节的换回；捕获位置与点模式的点大小的项改指原值槽（`PANVK_POLYGON_MODE_XFB_SHADOW_POS`、`_PSIZ`），另写深度偏移之前的位置与原点大小；被捕获的其余单槽输出各改指一个原值槽（`TEX0`～`TEX5`，共 6 个），原值槽写各顶点自己的值，原槽仍按平直取原三角形 provoking 顶点的值，原值槽分完时余下的槽退回不按平直取值并写一行原因；不用线段列表的对照做法。poly 按三角形记账与写（`panvk_gs_lower_debug::polygon_mode_gs`）。与应用几何着色器带流输出的变体是同一套做法，细节见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md#应用几何着色器的多边形模式变体)的"带流输出"。

### 线带的顶点序

线模式按应用给出的顶点序输出（带流输出时除外，见上一节末条），三条边依次是 `i→i+1`、`i+1→i+2`、`i+2→i`（`line_strip_input_order`）：线段列表是 `(i, i+1)`、`(i+1, i+2)`、`(i+2, i)`，线带是 `(i, i+1, i+2, i)`。本节的换回对两种做法相同，下文的"线带"指这三条边。

原因：同一个三角形无论来自列表、带还是扇，硬件收到的是同一条线带，起点与三条边的方向都相同。线框的像素因此不取决于三角形在带里的序号。

几何着色器读到的三个输入顶点经过 poly 的输入拓扑映射。列表、扇与带的偶数号三角形读到的就是应用的顶点序，线带原样输出。带的奇数号三角形读到的是对调过两个顶点的顺序（见上文"剔除"一节），按它出线带时三条边的方向都与应用给出的相反，硬件收到的线带与列表拓扑画同一个三角形时不同。线模式因此把对调过的两个顶点换回来：

| provoking vertex | 读到的三个输入顶点 | 线带的 4 个顶点取输入顶点 |
|---|---|---|
| 取第一个 | `(i, i+2, i+1)` | 0、2、1、0 |
| 取最后一个 | `(i+1, i, i+2)` | 1、0、2、1 |

对调两个顶点的映射与它的逆相同，换回表与 poly 的映射是同一个算式（`panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_odd_strip_vertex`）。

判断"带的奇数号三角形"要三个运行时的值：输入拓扑、图元号、provoking vertex 约定。生成器读的是 poly 做映射时读的同一组（`nir_load_input_topology_poly`、`nir_load_primitive_id`、`nir_load_provoking_last`）：前两个由 poly 降成几何参数缓冲与调用号的读取，第三个是图形 sysval。三个都不进键，输入拓扑与 provoking vertex 约定是动态状态时同一份着色器照样适用。属性按这样得到的输入顶点号读，位置从已加深度偏移的三个位置里按同一个顶点号选。

只改输出的次序：朝向、剔除、深度偏移与视口参数仍按读到的顶点序计算。点没有方向，点模式不读这些值，按读到的顶点序输出。"线模式换回、点模式不换"由 `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_line_app_order` 一处给出，生成器按它分支，选路的诊断行按它写。

拆段之后硬件画的是 poly 拆出的光栅化段：它按顶点号重新运行几何着色器，图元号由顶点号解出，输入拓扑从几何参数缓冲读。上面的换回在这一段里同样生效：离线单测按一次"6 个顶点的三角形带、非索引直接绘制"的参数缓冲内容在光栅化段上求值，带的奇数号三角形输出的线带与三角形列表画同一个三角形时，4 个位置逐位相同（见 [testing.md](testing.md) 的 `test_rast_strip_order`）。

### 线框的像素：三角形带与三角形列表的差别

按线带加图元重启、位置 FIFO 格式 `Basic` 画线框时，同一三角形在三角形带里画出的像素与在三角形列表里可能不同：带里先画过别的线带时，后续三角形某个顶点参与的最小斜率边会偏约 0.15 像素，逐行换列后多画或少画一列。原因是 `Basic` 位置 FIFO 按前一个顶点编码位置，两个顶点相距远时精度不够 `[推断]`。

现行做法：绑了线模式多边形模式几何着色器的绘制，`PRIMITIVE_FLAGS` 的 `Position FIFO format` 缺省写 `Extended`，该偏差消失；`PANVK_DEBUG` 含 `polygon_mode_fifo_basic` 时退回 `Basic`，供上板对照。点模式、三角形与应用直接画的线和点不改。线带加图元重启仍是缺省画法；线段列表留作 `PANVK_DEBUG` 位 `polygon_mode_line_list` 的对照。适用范围与代价见下文"位置 FIFO 格式"。

### 图元重启打开的索引三角形带

图元重启打开的索引绘制在几何着色器之前由展开内核换成不带重启的列表（`src/panfrost/libpan/geometry.cl` 的 `panlib_gs_unroll_restart`，流程见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md)的"间接绘制与图元重启"一节）。展开按重启值把索引分成段，每一段单独按应用的拓扑分解；三角形带的奇数号三角形在展开时按同一个保持绕向的映射对调两个顶点（`src/poly/prim.h` 的 `poly_map_vertex_in_tri_strip`），图元号在每个重启之后从 0 重新计。展开后的图元按段的先后连续排列。

几何着色器在这类绘制里读到的拓扑是三角形列表，图元号是展开后的序号，跨重启段连续计。段内的奇偶因此从图元号看不出来。例：索引 `0 1 2 3 4 R 1 2 3 4`（`R` 是重启值）展开成 5 个三角形，第二段的两个三角形是展开后的第 3、4 个，在段内是第 0、1 个；展开后的第 3 个没有对调，第 4 个对调过，与序号的奇偶正好相反。

线模式画这类绘制时，展开内核为每个展开出来的图元另存一个字节的对调标志，几何着色器按标志把线带换回应用的顶点序：

- 取值：该图元在展开时对调过为 1，否则为 0（`src/poly/prim.h` 的 `poly_tri_strip_prim_swapped`）。
- 位置：标志区紧贴在展开后的索引区之前，与索引区是同一次 heap 分配，按 16 字节取整；展开后第 p 个图元的标志在索引区起点之前第 p + 1 个字节（`poly_unrolled_swapped_flag_address`）。标志区倒着放，是因为几何着色器只知道索引区的起点（顶点参数缓冲 `poly_vertex_params` 的 `index_buffer`，由 setup 内核写），不知道标志区的长度。
- 存与读的条件是同一个纯函数 `panvk_polygon_mode_swapped_flags`，四项同时成立：绑的是多边形模式几何着色器；模式是线；这次绘制要展开（索引绘制且图元重启打开）；应用的拓扑是三角形带。发展开内核的一方（`csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_launch_chain`）把结果作为内核的入参 `swapped_flags`，绘制准备把同一个结果写进图形 sysval 的 `polygon_mode_restart.swapped_flags`。其余绘制的展开内核不分配标志区，展开结果与分配的大小都不变。
- 读法：生成器在 sysval 的开关为 1 时才读标志（标志区不存在时地址无效）。读之前把图元号夹到每实例的输入图元数以内（几何参数缓冲的 `grid[0]`）：光栅化段会为不属于任何图元的顶点号运行，那里由顶点号得到的图元号可以越界。实例化绘制的每个实例读同一份标志。

"换过没有"的两个来源在 `line_strip_input_order` 里合成一个布尔量：没有展开的绘制按"拓扑是带且图元号为奇数"，展开的绘制按标志；换回表是同一张。朝向、剔除、深度偏移与平面插值属性的取法都不读标志，展开结果的绕向在线模式与填充模式下相同。

带直接画与展开后画的差别只在"换过没有"的来源，输出的线带相同：同一个三角形在不带重启的带、带重启的索引带与三角形列表里，三条边的起点与方向都一样。

### 朝向、平面插值属性与点大小

三角形朝向作为平面插值输出：每个输出顶点写同一个值，正面 1.0、背面 0.0。片元着色器在多边形模式开关打开时按本图元读它当 `gl_FrontFacing`；没打开时仍取硬件值（硬件对线与点计算的朝向没有意义，这正是朝向要自己算的原因）。

应用的平面插值属性没有这样的处理：生成器不知道哪些槽是平面插值（限定符在片元着色器里，两个阶段可以分开编），每个输出顶点带对应输入顶点的值，硬件对线带的每一段取该段的 provoking vertex。三条边因此各取三角形一个顶点的值，其中一条取到原三角形的 provoking vertex 的值。线带的顶点序不改变这一点，只决定哪条边配哪个顶点。

线模式不写点大小：poly 对线段列表与线带的输出都会把点大小从 rast 的输出里剔掉（`src/poly/nir/poly_nir_lower_gs.c`）；点模式 poly 也会给没写点大小的点输出补 1.0（`src/compiler/nir/nir_lower_point_size.c`），本模块显式写同一个值。

### poly 拆出的形状

剔除是运行时的，输出顶点数编译时定不下来，poly 拆出的形状是动态索引（`POLY_GS_SHAPE_DYNAMIC_INDEXED`），count 与主 GS 两段都在（`src/poly/nir/poly_nir_lower_gs.c`）。直通几何着色器的静态形状折空路径用不上，绘制要走完整的派发链，六段依次是软件顶点着色器、count、前缀和、pre-GS、主 GS 与 rast。派发次序见[几何、细分与流输出](../../gs-tess-so/README.md)的"派发链的六步"一节。运行时 `cullMode` 是 sysval 读取、不是常数，编译器折不掉这个分支；单测用替身值证明 `NONE`（0）会把形状折成静态，其余取值保持动态。顶点或域着色器带流输出时每个三角形都发出（被剔除的位置 w 写 NaN），数量是常数，形状可以是静态的，见下面的"带流输出"。

### 并发与加锁

生成与缓存持设备级锁，两条命令缓冲同时遇到同一个键时只编一次（`panvk_vX_internal_gs.c` 的 `get_polygon_mode_gs`）。

## VK-RAST-FILL-SLOT 朝向槽与固定槽

朝向输出占 `VARYING_SLOT_FACE`（槽号 24）。Vulkan 应用声明不了这个槽：`gl_FrontFacing` 在片元阶段是系统值，bifrost 用硬件的 `PRIMITIVE_FLAGS` 读、不占 varying 缓冲（`bifrost_compile.c`）；PanVK 现有的固定槽（视口号 23、`CLIP_DIST0/1` 17/18、`CULL_DIST0/1` 19/20）都不是它，一般 varying 从 `VARYING_SLOT_VAR0`（32）起。朝向与应用可用的槽因此不冲突（`panvk_polygon_mode_gs.h`）。

它必须进 varying 缓冲的固定槽掩码，不然槽 24 的偏移与 `VARYING_SLOT_VAR0` 相同（算式见[裁剪与剔除距离的设计](../clip-cull/design.md)的"固定槽"一节）。应用打开 `fillModeNonSolid` 时掩码加这一位，顶点、几何、片元三个阶段共用一份（`panvk_polygon_mode_fixed_varying_mask`、`panvk_vX_shader.c`）；能力没打开时不加位，槽号与本模块改动之前相同。绘制时排描述符的掩码（`csf/panvk_vX_cmd_draw.c` 的固定槽掩码）加同一位、片元着色器按槽 24 读，两处都已接上。能力报出后的槽次序：朝向槽排在视口号之后（17、18、19、20、23、24 按槽号排），一般 varying 接在其后。

## VK-RAST-FILL-DRAW 绘制时的选路与输出图元

### 选路

选路在 `csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_polygon_mode`，每次绘制（直接两条与间接五条，汇入 `panvk_cmd_draw` 与 `panvk_cmd_draw_indirect` 两个内部函数）在 `cmd_gs_bind_passthrough` 之前调用（`csf/panvk_vX_cmd_draw.c`）。两套内部几何着色器共用一个绑定槽（`bind_passthrough_gs`），这一边把绑定完全定下来，`cmd_gs_bind_passthrough` 见到绑着的多边形模式几何着色器就跳过。

绑定的条件，全部满足才绑：

| 条件 | 不满足时 |
|---|---|
| 设备打开 `fillModeNonSolid`（应用建设备时打开、且能力报出） | 不选路，绑定状态与没有这套机制时相同 |
| `polygonMode` 是 LINE 或 POINT | 不选路（FILL 与点、线拓扑仍然画，模式不影响它们） |
| 拓扑分解后是三角形（`LIST`、`STRIP`、`FAN`）或带邻接的三角形（两种 `WITH_ADJACENCY`） | 不选路，不写日志 |
| 没有应用的几何着色器、渲染通道不是多视图（顶点或域着色器带不带流输出都一样） | 按填充画，限次写一行日志；应用绑了输出三角形带的几何着色器、且它有多边形模式变体时（带不带流输出都一样），改绑变体（见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md#应用几何着色器的多边形模式变体)），应用几何着色器输出点或线时不选路 |
| 数量在 CPU 上的直接绘制（没有细分、不是间接），换成多边形模式几何着色器或变体之后光栅化段的索引数或索引值超出 32 位 | 按填充画，限次写一行 `drawn filled: with the internal polygon mode geometry shader …`（或 `application polygon mode variant`），写出超限的那一项与取值、形状、每图元索引槽数、索引值跨度、顶点数与实例数。判法与数量在 GPU 上的绘制为什么不判，见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md#应用几何着色器的多边形模式变体)的"光栅化段的索引放不放得下 32 位" |

选路的键来自顶点着色器的硬件变体（输出位、裁剪与剔除距离个数；顶点着色器带流输出时另有流输出信息与各缓冲步长），设备级按键缓存 `get_polygon_mode_gs` 第一次遇到才编，查找与编译持设备级锁（`panvk_vX_internal_gs.c`）。编译路径与应用几何着色器相同（poly 拆四段），sysval 偏移由驱动经 layout 传入。

管线编译时的一个配套：软件顶点着色器变体只在顶点着色器的输出可能要写进顶点输出缓冲时编（下一阶段有几何着色器、顶点着色器带流输出等，全部条件见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md)的"绑定判据与软件变体判据是同一个算式"一节）；多边形模式是动态状态，绘制时才绑内部几何着色器，管线编译时不知道，因此应用打开 `fillModeNonSolid` 时每个顶点着色器也编软件变体（`panvk_vX_shader.c`）。能力不打开时不编，变体与改前相同。

### 选路的诊断行

环境变量 `PANVK_DEBUG` 含 `polygon_mode` 时，绘制绑上多边形模式几何着色器就写一行（`csf/panvk_vX_cmd_gs_bind.c` 的 `polygon_mode_route_diag`，原文由 `panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_diag_format` 生成）。缺省不写。

- 内容：输入来自顶点着色器还是域着色器；应用的输入拓扑（有细分时是细分器输出的图元）；`polygonMode`；provoking vertex 约定；图元重启的动态状态；带的奇数号三角形是否按应用的顶点序出线，以及"换过没有"取自输入拓扑与图元号还是展开内核存的对调标志。
- 写在绑定处，不写在编译处：键里只有模式，拓扑、provoking vertex 约定与图元重启都是运行时读的，同一份着色器服务各种取值。
- 限次：每台设备每种状态组合只写一次。组合按拓扑（列表、带、扇、其他）、模式、约定、输入来源与图元重启共 64 种，已写过的组合记在设备的 `polygon_mode_gs.diag_logged` 位图里，持设备级缓存的锁读写；开关没打开时不取锁。
- 选不了路、按填充画的绘制不写这一行，它们有自己的限次日志（原因、模式、拓扑）。

例：三角形带、线模式、provoking vertex 取第一个、图元重启关的绘制写出

```
panvk: polygon mode route: internal polygon mode GS bound, input from the vertex shader, topology TRIANGLE_STRIP (class triangles), polygonMode LINE, provoking vertex first, primitive restart off, odd strip triangles emitted in application vertex order: yes (topology and primitive id)
```

### 位置记录

环境变量 `PANVK_DEBUG` 含 `polygon_mode_positions` 时，线框与点填充的绘制把三样数据写进日志：顶点着色器的输出、主几何段写的索引、光栅化段交给硬件的位置。缺省不打开。用途是在开发板上核对 GPU 实际计算出的位置。

- 着色器：打开后，多边形模式几何着色器的光栅化段在写位置输出之前，把同一个值另写一份到记录缓冲（`panvk_nir_lower_gs.c` 的 `panvk_nir_trace_rast_positions`）。编译入口按着色器的名字认出多边形模式几何着色器，应用的几何着色器与直通几何着色器不加（`panvk_vX_shader.c`）。开关是进程级的，不进键。
- 记录缓冲：按光栅化段的顶点号分槽，64 槽，每槽 8 个 32 位字：位置的 x、y、z、w 位形，标记，顶点号，实例号，保留。每个输入图元占的顶点号个数按输出图元取（`panvk_polygon_mode_gs_vertex_stride`）：线带与点 4 个，64 槽覆盖前 16 个输入图元；线段列表 8 个，覆盖前 8 个。槽的位置只由顶点号决定：硬件为同一个顶点号运行几次，写的都是同一槽、同一组值。没有运行过的顶点号，槽里没有标记。记录写与其他内存写一样只在位置段执行。
- 地址：记录缓冲的地址与槽数放在几何参数缓冲的 `xfb_trace`、`xfb_trace_records` 两个字段里。这两个字段原本供流输出的写记录（`RK_GS_XFB_TRACE`）使用；多边形模式几何着色器不带流输出时，它的绘制上这两个字段没有别的读者。它带流输出、写记录开关又打开时，编译时不加记录写、绘制时不记位置，写一行 `polygon mode positions #… skipped: the polygon mode geometry shader captures transform feedback and RK_GS_XFB_TRACE uses the same geometry parameter fields`。顶点号不小于槽数时不写；不记录的绘制槽数是 0。
- 绘制：只记绑了多边形模式几何着色器的直接绘制，进程内前 16 次，每个命令缓冲最多 4 次（`csf/panvk_vX_cmd_gs_trace.c` 的 `gs_params_set_polygon_mode_trace`）。间接绘制与细分输入的绘制不记，槽数保持 0。
- 读回：命令缓冲重置或销毁时读回并写日志（`cmd_polygon_mode_trace_flush`）。三块内存都在命令缓冲的内存池里，读回排在内存池回收之前。
- 开关关着时：编出的着色器不读这两个字段，不分配记录缓冲，命令流不变。

日志的行都以 `panvk: polygon mode positions #<序号>` 开头，序号是进程内第几次记录的绘制。一次绘制依次写：

| 行 | 内容 |
|---|---|
| 汇总，1 行 | 命令缓冲、输入拓扑的编号、`polygonMode`、顶点数、实例数、输入图元数、图元号的位数、每个图元的索引槽数 |
| `vertex shader output v<n> xyzw:`，每个顶点 1 行 | 顶点输出缓冲里位置的四个位形（实例 0 的前 16 个顶点） |
| `primitive <p>, rast indices:`，每个输入图元 1 行 | 主几何段写进索引缓冲的索引；被剔除的图元全是 `ffffffff` |
| `topology <拓扑>, primitive <p>, rast output xyzw:`，每个输入图元 1 行 | 光栅化段为这个图元的各个顶点号交给硬件的位置，顶点之间用 `|` 分开；没有运行过的顶点号写 `not shaded`（`panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_positions_format`） |

线模式的索引是"图元号 × 步长 + 第几个输出顶点"，后跟重启值：线段列表步长 8、每个图元 6 个顶点号与 3 个重启值，线带步长 4、每个图元 4 个顶点号与 2 个重启值。位置一行写的顶点数是输出顶点数（线段列表 6、线带 4、点 3）。没开深度偏移时，光栅化段的位置应与对应顶点的顶点着色器输出逐位相同。

诊断变体多了两次读取与一次条件写，编出的程序与缺省的变体不同。判读位置记录时同时取结果图：图像与不开记录时相同，记录才说明缺省变体的情形。

### 绘制转储

环境变量 `PANVK_DEBUG` 含 `polygon_mode_draw` 时，线框与点填充的绘制把光栅化段那次 RUN_IDVS 实际用的硬件状态写进日志。缺省不打开。用途是在开发板上逐字段比较两次绘制的硬件状态：驱动填的参数可以离线核，这份转储取的是命令流在 GPU 上执行到那条指令时寄存器里的值。

- 取法：RUN_IDVS 发出之后，命令流把 IDVS 的 0～60 号寄存器存进转储缓冲，再从 `TILER_CTX` 寄存器指向的地址读 tiler 描述符的前 16 个字存进去（`csf/panvk_vX_cmd_draw.c` 的 `polygon_mode_draw_capture`）。RUN_IDVS 在发出时读寄存器，紧接着存下的就是它用的值。RUN_IDVS 指令里的 `PRIMITIVE_FLAGS` 覆盖位与驱动的视口 sysval 不在寄存器里，由 CPU 一并记下。
- 缓冲布局：80 个 32 位字，第 0～60 个是寄存器，第 64～79 个是 tiler 描述符（`panvk_polygon_mode_draw.h`）。
- 记哪些绘制：与位置记录相同，绑了多边形模式几何着色器的直接绘制，进程内前 16 次，每个命令缓冲最多 4 次；序号与位置记录共用。只开这一项、不开位置记录时，日志仍写位置记录的汇总、顶点着色器输出与索引各行，不写光栅化段的位置。
- 读回与解码：命令缓冲重置或销毁时，在位置记录各行之后写出（`csf/panvk_vX_polygon_mode_draw.c`）。v10 按字段解码；其他架构只写原始字。命令流没有执行到那里时缓冲全 0，只写一行并说明没有取到。
- 开关关着时：不分配缓冲，命令流不变。着色器在开关打开与关着时都相同。

日志的行都以 `panvk: polygon mode draw #<序号>:` 开头，一次绘制依次写：

| 行 | 内容 |
|---|---|
| `variant` | 对照变体的名称、`PRIMITIVE_FLAGS` 覆盖位、驱动的视口 sysval（缩放与偏移的位形与十进制值） |
| `draw:` | 索引数、实例数、索引偏移、顶点偏移（有符号）、实例偏移、全局属性偏移、索引缓冲的地址与大小 |
| `primitive flags:` | `TILER_FLAGS` 寄存器与覆盖位的原值，及寄存器的各个字段：画线模式、索引类型、图元重启、位置 FIFO 格式等 |
| `dcd0:`、`dcd1:` | `DCD0`、`DCD1`、`DCD2` 的原值与各字段：剔除位、正面方向、多重采样、首尾像素对齐（`aligned_line_ends`）、采样掩码、渲染目标掩码等 |
| `raster:` | 剪刀框、深度夹取的上下限、线宽（`PRIMITIVE_SIZE`）、varying 大小 |
| `tiler context` | 描述符地址、多边形列表、层级掩码、采样图样、首顶点约定、帧缓冲宽高、层数、heap 地址 |
| `pointers:` | 资源表、推常量、着色器程序、线程存储、混合、深度模板与遮挡查询各寄存器的地址 |
| `idvs sr [a..b]:`、`tiler context words [a..b]:` | 寄存器与 tiler 描述符的原始字，每行 16 个 |

### 对照变体

环境变量 `PANVK_DEBUG` 含下列任一位时，光栅化段那次绘制读的索引缓冲在绘制之前被命令流改写，看画出的像素随同一次绘制里的哪项内容变化。缺省都不打开。只作用于位置记录所记的那些绘制，着色器、几何参数与各段计算都不变（`far_edge` 另改剔除的 sysval）。下文的"图元"都指实例 0 的输入图元，"原索引"指主几何段写的索引。

| 位 | 改写 | 用来核 |
|---|---|---|
| `polygon_mode_keep_last` | 除最后一个图元以外，每个图元的索引全部写成重启值，只剩最后一个图元的边 | 其他图元起不起作用 |
| `polygon_mode_shift_last` | 先照上一项处理，再把最后一个图元的线带索引写成"图元号 × 4 + 第几个顶点 + 8"、其后的槽写重启值，并把 IDVS 的顶点偏移写成 -8 | 索引值起不起作用 |
| `polygon_mode_keep` | 环境变量 `PANVK_POLYGON_MODE_KEEP` 列出的图元保持原索引，其余图元的索引全部写成重启值 | 哪一个图元起作用 |
| `polygon_mode_last_first` | 最后一个图元的原索引移到索引缓冲最前，其余图元的原索引按原次序依次后移一个图元 | 先后次序起不起作用 |
| `polygon_mode_far_edge` | 线模式的绘制不剔除，索引按上一项的次序改写 | 绘制的包围范围起不起作用 |
| `polygon_mode_indices` | 全部索引槽按环境变量 `PANVK_POLYGON_MODE_INDICES` 给出的值依次改写，个数不足的槽写重启值 | 任意的先后与组合（同一个图元画两遍、退化线在前等），不出新的驱动包 |

- `shift_last`：硬件的顶点号是索引值加顶点偏移，光栅化段仍按原来的顶点号计算位置，硬件读到的索引值大 8。两个三角形的列表里，第 1 个三角形的索引 `04`～`07` 变成 `0c`～`0f`，与六个顶点的三角形带里第 3 个三角形相同。按没有被剔除的线带写，最后一个图元被剔除时写出的位置没有意义；只用于线带（缺省做法），打开 `polygon_mode_line_list` 时不适用。
- `keep`：保留集合是逗号分开的十进制图元号（0～31），例如 `PANVK_POLYGON_MODE_KEEP=0,3`；环境变量没有设、写错或列出了这次绘制没有的图元时不适用（`panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_keep_parse`）。只保留最后一个图元时与 `keep_last` 相同。
- `last_first`：只改先后，索引的值不变；被剔除的图元移动之后仍全是重启值。六个顶点的三角形带按 3 0 1 2 的次序画。
- `far_edge`：不剔除由绘制准备把图形 sysval 的 `polygon_mode.cull_mode` 写成 `VK_CULL_MODE_NONE` 实现（`panvk_vX_cmd_draw.c` 的 `cmd_prepare_draw_sysvals`），不改着色器；作用于进程内所有线模式的绘制，不只是记录的那些。两个三角形的列表里，原本被剔除的第 0 个三角形（v0 v1 v2）画在第 1 个之后，这次绘制的包围范围与六个顶点的三角形带相同，而第 1 个三角形之前没有画过别的图元。第 0 个三角形的边是参考里没有的像素，用例因此必然失败，判读只看边 v3—v4 的像素。
- `indices`：值是逗号或空格分开的十六进制数，每个 1～8 位、不带 `0x`，至多 96 个，例如 `PANVK_POLYGON_MODE_INDICES=0000000c,0000000d,0000000e,0000000f`（`panvk_polygon_mode_indices_parse`）。第 i 个值写进实例 0 的第 i 个索引槽，其余的槽写 `ffffffff`。每个值必须是 `ffffffff` 或这次绘制里光栅化段有的顶点号（小于"图元数 × 每个图元的顶点号个数"，线带 4、线段列表 8）；值多于槽数或超出范围时不适用（`panvk_polygon_mode_indices_reject`）。被剔除的图元的顶点号也在范围里，光栅化段为它计算的位置没有意义。
- 除 `shift_last` 以外都对线带与线段列表适用。几位同时打开时按 `indices`、`shift_last`、`keep_last`、`keep`、`far_edge`、`last_first` 的次序取第一位（`panvk_polygon_mode_variant_pick`）。
- 改写的时刻：主几何段写完索引之后（派发链末尾的等待与缓存清理之后），RUN_IDVS 之前（`csf/panvk_vX_cmd_draw.c` 的 `polygon_mode_variant_apply`）。写定值的四项（`keep_last`、`shift_last`、`keep`、`indices`）每 12 个字一组装进暂存寄存器存出。重排的两项（`last_first`、`far_edge`）先把原索引整段拷进命令缓冲内存里的一块暂存区，再逐字从暂存区装回、成组存回索引缓冲：同一组里的源字可能已被改写，不就地交换。存完再清理并失效 L2 与 LSC，IDVS 读到的是改写后的索引。哪些字写什么值、取哪个原字由纯函数给出（`panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_variant_word`、`panvk_polygon_mode_variant_group`）。
- 一组里要改的字不连续时（例如 `keep` 保留 `0,3`：第一组的 12 个字里只改后 6 个），按连续的段分开存，每段一次 STORE_MULTIPLE，寄存器从段的第一个字对应的那个起，掩码从第 0 位起连续，偏移量指向段的第一个字（`panvk_polygon_mode_store_runs`）。不能用带空位的掩码跳过中间的字：开发板实测，掩码 `0xfc0` 的 6 个值写进了第 0～5 个字，不是第 6～11 个字，与"选出的寄存器依次写到从偏移量起的连续地址"相符 [推断]。分段存的结果与按哪种解释都相同。
- 生效的记录：用上变体时写一行 `panvk: polygon mode variant applied to draw #<序号> on command buffer <地址>: <说明>, output <line strip 或 line list>, <n> index slot(s) per primitive`；说明同时写进绘制转储的 `variant` 一行（`panvk_polygon_mode_variant_describe`），例如 `keep (primitives 0,3 of 4)`、`last_first (primitive order 3 0 1 2)`、`far_edge (culling off, primitive order 1 0)`。
- 不适用的绘制：点模式、`shift_last` 遇上线段列表、实例数不是 1、没有输入图元、每个图元的索引槽少于输出顶点数、超过 96 个字（线段列表超过 10 个图元）、光栅化段不读主几何段写的 32 位索引、`keep` 的保留集合为空或超出图元数、重排的两项遇上少于 2 个图元、暂存区分不到内存。这些绘制仍然正常画，并写一行警告：`panvk: polygon mode variant <名称> not applied to draw #<序号> on command buffer <地址>: <原因> (…)`，括号里是拓扑、实例数、每个实例的图元数与每个图元的索引槽数。
- 同时打开位置记录时，日志里的 `rast indices` 是改写之后的索引；`rast output` 一行仍按原来的图元号读槽（位置记录按顶点号分槽，与索引的先后无关）。

### 读回位置 FIFO

环境变量 `PANVK_DEBUG` 含 `polygon_mode_readback` 时，光栅化段那次绘制完成之后，命令流把硬件的位置 FIFO 整块拷进命令缓冲内存，命令缓冲重置或销毁时按顶点查找并写进日志。缺省不打开。用途：位置记录写的是着色器计算的值，这里取的是硬件存下、交给分块器的那份。

- 位置 FIFO 是什么：v10 的 tiler 描述符有一块几何缓冲（`genxml/v10.xml` 的 `Tiler Context` 的 `Geometry buffer` 与 `Geometry buffer size`）。gallium 为它分的缓冲叫 `Temporary Geometry buffer`，大小是 `POSITION_FIFO_SIZE`（64 KB，`gallium/drivers/panfrost/pan_csf.c`）。PanVK 把它放在 tiler heap 描述符之后 4 KB 处，大小 `PANVK_CSF_GEOM_BUF_SIZE`（64 KB，`csf/panvk_cmd_buffer.h`；`csf/panvk_vX_gpu_queue.c` 的 `init_tiler`（WDDM 创建钩子在 `csf/panvk_vX_gpu_queue_wddm.c`）），由同一队列的所有绘制共用。位置段把位置存进这块缓冲、再交给分块器 [推断]；缓冲的格式没有公开资料。
- 取法：RUN_IDVS 之后等全部迭代器的记分板（这次 IDVS 完成），清理并失效 L2 与 LSC，再由命令流拷三样到读回缓冲（`csf/panvk_vX_cmd_draw.c` 的 `polygon_mode_readback_capture`）：tiler 描述符第 8、9 个字（几何缓冲字段的原值，地址与右移 12 位的大小编在一起）、第 6、7 个字（heap 描述符的地址）、heap 描述符的 8 个字；然后是几何缓冲的全部 64 KB，每次 8 个字循环拷贝。几何缓冲的地址取 tiler 描述符里的字段减去大小的编码；原值写进日志，可核对这一减法。
- 读回与查找：命令缓冲重置或销毁时，在位置记录各行之后写出（`csf/panvk_vX_cmd_gs_trace.c` 的 `polygon_mode_readback_print`）。对实例 0 的前 16 个顶点，按驱动的视口 sysval 把顶点着色器输出的裁剪坐标换成窗口坐标（x ÷ w × 缩放 + 偏移），在拷贝里找相邻两个字按 float 读、与窗口坐标的 x、y 都相差不到 1 像素的位置；另找与裁剪坐标的 x、y 位形逐位相同的位置（`panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_fifo_find`）。每个顶点列出前 8 处，每处写其后 4 个字与相对窗口坐标的差。最后写非零的原始字，每行 8 个，最多 64 行。
- 记哪些绘制：与位置记录相同。读回在绘制转储之后进行，两者可以同时打开。
- 开关关着时：不分配缓冲，命令流不变。打开时这次绘制之后多一次等待（IDVS 完成）与约 2048 次循环的拷贝。
- 开发板实测，这块缓冲里查不到这次绘制的位置（见上文"线框的像素"一节）。读回不再扩展。

### 候选修法

下列两位都由环境变量 `PANVK_DEBUG` 打开，缺省都关，关着时命令流与描述符不变。它们作用于进程内所有绑了线模式多边形模式几何着色器的绘制（不只是位置记录所记的那些），可与位置记录、绘制转储和对照变体同时打开。开发板上两位都不起作用（见上文"线框的像素"一节），保留作对照；起作用的位置 FIFO 格式已定为缺省，见下文"位置 FIFO 格式"。

| 位 | 做法 | 能分开的事 | 代价 |
|---|---|---|---|
| `polygon_mode_split` | 光栅化段按图元拆成多次 RUN_IDVS：第 i 次的 `INDEX_OFFSET` 是 i × 每个图元的索引槽数，`INDEX_COUNT` 是每个图元的索引槽数，其余状态不变 | 硬件在每次绘制开始时是否回到同一个状态：通过则说明偏差只在同一次绘制内累计 | 每次绘制多发"图元数 - 1"次 RUN_IDVS，绘制次数随图元数增长 |
| `polygon_mode_barrier` | DCD 的第 0 个标志字设 `Primitive Barrier`（第 10 位），其余不变 | 图元之间的先后等待能否消除偏差 | 失去这次绘制与前后绘制的重叠 [推断] |

- `polygon_mode_split` 只拆这样的绘制：线模式、读主几何段写的 32 位索引、直接绘制（索引数由 CPU 填）、只有一个 tiler 描述符（层数不超过 8，且不是不知道层数的次级命令缓冲）、光栅化段实例数 1、索引数是每个图元索引槽数的整数倍（`panvk_polygon_mode_split_count`）。拆分由命令流循环实现，循环计数用 16 号暂存寄存器；每次 RUN_IDVS 之后 `INDEX_OFFSET` 加每个图元的索引槽数（`csf/panvk_vX_cmd_draw.c` 的 `polygon_mode_split_prepare`、`emit_gs_rast_idvs`）。被剔除的图元也发一次，它的槽全是重启值。
- `Primitive Barrier` 的来源：`genxml/v10.xml` 的 `DCD Flags 0` 只有位名，没有公开的说明。上游 PanVK 只在帧缓冲屏障（`csf/panvk_vX_cmd_draw.c` 的 `cmd_fb_barrier`：读帧缓冲之前插入一次不写颜色与深度的全屏绘制）里设它。按位名与这处用法，它要求这次绘制的图元等前面的图元处理完再进入 [推断]。它按绘制设，不能在同一次绘制的图元之间起作用时，结果应与缺省相同。
- 查过但没有加的：`aligned_line_ends`（DCD 第 13 位，gallium 在非矩形线时设，PanVK 在 Bresenham 画线模式下设）只改线端的取法，开发板上错的是边的中段，与次序无关；`allow_primitive_reorder` 已经是 0；tiler 的 `Hierarchy Mask` 按渲染通道定，改它会影响通道里所有绘制。

### 位置 FIFO 格式

绑了线模式（LINE）多边形模式几何着色器的绘制，`PRIMITIVE_FLAGS` 的 `Position FIFO format` 写 `Extended`；其余绘制按上游的判法取（`panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_extended_fifo`，绘制路径 `csf/panvk_vX_cmd_draw.c` 的 `set_tiler_idvs_flags` 与离线单测共用）。

两种格式能查到的差别：

- 字段与取值：`genxml/v10.xml` 的 `Primitive Flags` 第 22～23 位，`FIFO format` 枚举 `Auto` 0、`Basic` 1、`Extended` 2。只有名字，没有说明。
- 上游何时取 `Extended`：PanVK 在点列表下写点大小，或顶点阶段写层号、图元号时（`needs_extended_fifo`），其余取 `Basic`；gallium 的 `pan_csf.c` 在写点大小时取 `Extended`；帧缓冲屏障的全屏绘制取 `Basic`。判法在 `bifrost_compile.h` 的 `valhal_writes_extended_fifo`：输出含点大小、层号或图元号（`VALHAL_EX_FIFO_VARYING_BITS`）才要扩展格式，不画点时点大小的写由 `no_psiz` 变体去掉，多视图时不去掉。
- 记录：位置段按顶点下标经资源表 61 写进硬件管理的缓冲；点大小、层号、图元号按属性输出写，下标加 4，层号写在段内偏移 2、图元号写在偏移 12（`bifrost_compile.c` 的 `bi_emit_store_vary` 一支）。按视图写位置时，每个视图的下标间隔基本格式是 4、扩展格式是 8（同一处的 `position_fifo_stride`）。由此推断扩展格式每个顶点的记录是基本格式的两倍，多出的部分存这三个字段 [推断]。
- 记录里位置怎样编码没有公开资料。开发板上 `Basic` 的偏差随前一个顶点的远近变化（见上文"线框的像素"一节），由此推断 `Basic` 按前一个顶点编码位置、两点相距远时精度不够 [推断]。

适用范围：

- 只改线模式。光栅化段只写一份位置：多视图绘制按视图拆成多遍（`panvk_view_index.h`），不按视图写位置，因此不受上一条的下标间隔影响；扩展格式多出的字段没有着色器写。点模式（POINT）的几何着色器写点大小，本来就取 `Extended`，不变。
- 三角形、应用直接画的线（`VK_PRIMITIVE_TOPOLOGY_LINE_LIST`、`LINE_STRIP`）与点仍按上游的判法取，大多是 `Basic`。光栅化段交给硬件的就是普通的线带，应用直接画的、顶点相距远而又接近竖直或水平的线也可能有同样的偏差 [推断]；本模块不改它们，开发板上的核对用例见 [testing.md](testing.md) 的"开发板上要看的项"。
- 开发板实测，`Extended` 下 `back_triangle_strip_line` 的结果图与 `Basic` 下整幅差 70 个像素，v3—v4 之外的约 60 个也在其他边上：线模式的其他线框图像同样会有个别像素变化。

代价：每个顶点的位置记录变大（按上面的下标间隔推断是两倍 [推断]），占用与读写的是硬件管理的位置缓冲，驱动不分配这块内存，分配与命令流的长度都不变。只有线模式的多边形模式绘制付这份代价。

`PANVK_DEBUG` 含 `polygon_mode_fifo_basic` 时线模式退回 `Basic`，供上板对照；着色器本身要扩展格式的绘制仍取 `Extended`。

### 按输出图元取绘制模式与线宽点大小

绑了多边形模式几何着色器的绘制走几何路径，硬件画的是 rast 段输出的图元，以下都按它取，与应用的输入拓扑无关：

- `TILER_FLAGS` 的 `draw_mode` 按 `gs_info.mode` 取（`panvk_polygon_mode_draw.h` 的 `panvk_gs_rast_draw_mode`，绘制路径与离线单测共用）：LINE 缺省输出线带（`LINE_STRIP`），对照做法输出线段列表（`LINES`），POINT 输出点（`POINTS`）。图元重启两种线模式都打开：主几何段在每个图元的输出之后写一个重启值，被剔除的图元的槽全是重启值。
- `TILER_FLAGS` 的 `position_fifo_format`：LINE 取 `Extended`，POINT 与其他绘制按上游的判法取，见上文"位置 FIFO 格式"。
- 线宽：`prepare_tiler_primitive_size` 按 `panvk_idvs_needs_line_width` 的 GS 一支判，线段列表与线带都要写线宽，取动态状态的 `lineWidth`（同一文件、`panvk_cmd_gs_params.h`）。
- 点大小：POINT 模式 `is_points_primitive` 成立，点大小取顶点段写的值——几何着色器自己写了 1.0，PanVK 报 `polygonModePointSize = false`，应用写的点大小不搬（`csf/panvk_vX_cmd_draw.c`、`panvk_vX_physical_device.c`）。

### 并发与加锁

选路与描述符写在命令缓冲录制线程内进行，由应用按 Vulkan 的外部同步保证串行。键的查找与编译持设备级锁。

## VK-RAST-FILL-FS 片元朝向开关

### 触发条件

片元着色器编译时，应用打开 `fillModeNonSolid` 且程序用了 `gl_FrontFacing` 才注入。运行时由 `fs_polygon_mode.facing` 决定读朝向槽还是硬件值。

### 流程

朝向槽的值由绘制时的开关决定读不读。片元着色器与应用的顶点阶段分开编，编译时不知道绘制会不会绑多边形模式几何着色器，因此做成"能力位编进、sysval 运行时开"：

- 应用打开 `fillModeNonSolid` 时，片元着色器里 `gl_FrontFacing` 的取法改成 `开关 ? 朝向槽里的值 : 硬件的 gl_FrontFacing`（`panvk_nir_lower_fs_polygon_facing`）。没用 `gl_FrontFacing` 的程序一条指令不加。
- 替换的选择指令必须在旧值之前另读一次硬件朝向，不能引用旧值本身：`nir_def_rewrite_uses_after` 以新值为界往回找旧定义，找不到会穿过块头（`nir.c` 的 `assert(end)`），旧值还会被改写成它自己。读 `gl_FrontFacing` 的片元着色器在开发板上会触发这个断言；现在用 `nir_def_rewrite_uses` 整体替换。
- 开关是图形 sysval 的 `fs_polygon_mode.facing`，绘制准备每次绘制都算：绑了多边形模式几何着色器取 1，没绑取 0（`panvk_vX_cmd_draw.c`）。
- 同一次绑定的绘制上，几何着色器读的两个剔除状态 sysval（`polygon_mode.cull_mode`、`polygon_mode.front_ccw`）与深度偏移的一组 sysval（`polygon_mode_depth_bias`）按动态状态与深度附件格式填，对调标志的开关（`polygon_mode_restart.swapped_flags`）按这次绘制要不要存标志填；没绑的绘制不写这些字（同一文件）。
- 朝向槽在 varying 缓冲里的偏移靠固定槽掩码：编译侧与绘制侧排描述符的固定槽掩码都按 `fillModeNonSolid` 加同一位（`csf/panvk_vX_cmd_draw.c`）。

### 并发与加锁

注入在着色器编译线程内进行，NIR 由该次编译独占。

## 依赖的原因

- 依赖[几何、细分与流输出](../../gs-tess-so/README.md)的直通几何着色器机制：同一条拆段与编译路径、同一套键缓存与绑定的做法。
- 依赖[多视口与裁剪数组](../viewports/README.md)的视口数组与固定槽算式：朝向的视口缩放按同一格式读。
- 验证上的被依赖：`vkgeom -raster` 的六个填充模式用例按本模块的做法判（见 [testing.md](testing.md)）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用内部几何着色器把三角形换成线或点 | v10 的图元描述符与 DCD 都没有填充模式字段，硬件只能按拓扑画 | 在片元着色器里模拟边与点 | `genxml/v10.xml`；`panvk_nir_polygon_mode_gs` |
| 屏幕朝向按未除 w 的有向面积算 | 顶点可以在近平面后面，除 w 会出 NaN；三个 w 同号时与硬件算法一致 | 除 w 后按屏幕坐标的叉积判 | `panvk_polygon_mode_gs.c` 的 `screen_area_sign` |
| 视口缩放的符号按第一个顶点的视口号取 | 朝向只需一个符号；逐顶点取在视口 y 方向不同时做不到，且朝向本来就是按图元给的 | 逐顶点取视口号再合并 | `viewport_xy_sign` |
| 剔除在几何着色器里做，绑定后关闭 DCD 的两个剔除位 | 送 rast 的图元已经是线与点，硬件的朝向与剔除对它们不起作用；不关闭会重复剔一次 | 继续用硬件剔除位 | `panvk_polygon_mode_hw_cull_face`；`csf/panvk_vX_cmd_draw.c` |
| 深度偏移在几何着色器里按原三角形加到顶点深度上，绑定后关闭硬件的 `depth_bias_enable` | 硬件的深度偏移对点图元不起作用，点填充的点上没有偏移；关闭硬件一侧后偏移只有一处，结果不取决于硬件对线是否加偏移 | 继续只写 `DEPTH_STENCIL` 描述符；在片元着色器里写深度（要关掉提前深度测试） | `panvk_polygon_mode_gs.c` 的 `depth_bias_offset`、`biased_position`；`panvk_polygon_mode_hw_depth_bias` |
| 偏移以 `(o / 缩放 z) × w` 加在裁剪坐标的 z 上 | 裁剪坐标上的线性变换，不除 w，眼后的顶点与跨近平面的线同样成立 | 除 w 后在 NDC 上加再乘回 w | `biased_position` |
| 位置记录复用几何参数缓冲的 `xfb_trace`、`xfb_trace_records` 两个字段，记录写放在光栅化段的末尾 | 多边形模式几何着色器不带流输出时这两个字段在它的绘制上没有别的读者（带流输出且写记录开关打开时不记位置）；不改图形 sysval 的布局与参数缓冲的分配，缺省的变体与命令流不变。写在位置输出之前，记录的就是交给硬件的值 | 在图形 sysval 里加地址字段（要改布局）；在生成器里写记录（主几何段与光栅化段都会执行，分不出是哪一段写的） | `panvk_nir_lower_gs.c` 的 `panvk_nir_trace_rast_positions`；`csf/panvk_vX_cmd_gs_trace.c` 的 `gs_params_set_polygon_mode_trace` |
| 线模式保持线带加图元重启，线段列表只作 `PANVK_DEBUG` 位下的对照 | 开发板实测：线段列表下三角形带的线框与线带下整幅只差 1 个像素，两条失败用例照旧；缺省行为不为没有改善的改法变动。线段列表多用一半的顶点输出与索引槽。保留它，上板可与线带对照 | 缺省画线段列表（开发板上没有改善）；去掉线段列表（少一种对照） | `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_gs_output_prim`；`panvk_polygon_mode_draw.h` 的 `panvk_gs_rast_draw_mode` |
| 线模式的多边形模式绘制把位置 FIFO 格式写成 `Extended`，`PANVK_DEBUG` 位 `polygon_mode_fifo_basic` 退回 `Basic` | 开发板实测：`Basic` 下三角形带线框的边 v3—v4 随前面画过的顶点偏一列，拆成多次绘制、图元屏障都不消除；`Extended` 下正确。只改一个状态位，着色器、索引与命令流都不变；只用在线模式，其他绘制的取值与上游相同 | 按图元拆成多次绘制、图元屏障（开发板上不起作用）；对所有绘制都取 `Extended`（应用直接画的线是否受影响未查明，扩展格式的记录更大） | `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_extended_fifo`；`csf/panvk_vX_cmd_draw.c` 的 `set_tiler_idvs_flags`；`genxml/v10.xml` 的 `FIFO format` |
| 对照变体由命令流改写光栅化段读的索引，`far_edge` 另改剔除的 sysval；读回位置 FIFO 由命令流在绘制完成后拷贝 | 着色器、几何参数与各段计算都不变，每一项只改一处，结果的差别只能来自这一处；缺省的命令流与分配不变 | 在生成器里按键丢弃或重排图元（要改着色器与键，缓存里多出变体）；读回时由 CPU 直接读几何缓冲（同一队列的后续绘制会覆盖） | `csf/panvk_vX_cmd_draw.c` 的 `polygon_mode_variant_apply`、`polygon_mode_readback_capture` |
| 对照变体改写索引时按连续的段分开存，每段一次 STORE_MULTIPLE，掩码从第 0 位起连续 | 开发板实测带空位的掩码没有把值写到掩码位对应的字上；分段存的结果与硬件按哪种方式解释掩码无关 | 一组一次、用掩码跳过不改的字（开发板上 `keep` 保留 `0,3` 时写错了字）；逐字存（命令流长一倍以上） | `panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_store_runs` |
| 平直输出取原三角形 provoking 顶点的值，平直槽由绘制时的片元着色器定 | 规范的平直着色按原图元定，多边形模式只改光栅化；片元着色器单独编译，换法编译时不知道哪些槽平直，掩码经现成的 `poly_geometry_params::flat_outputs`（Asahi 的 hk 同样按片元着色器的平直掩码填它）交给几何着色器 | 把平直掩码放进键（片元着色器换了就要重编内部几何着色器，应用几何着色器的变体在编译时无法获得片元着色器）；按各条边自己的 provoking 顶点取值（与规范不符） | `panvk_polygon_mode_gs.c` 的 `move_outputs`、`panvk_fs_flat_input_slots`；`panvk_polygon_mode_flat_corner` |
| 带邻接的三角形走内部多边形模式几何着色器，只取第 0、2、4 个输入顶点 | 规范规定带邻接的三角形由第 1、3、5 个顶点组成，邻接顶点只给几何着色器看；内部几何着色器本来按每图元若干个输入顶点读，只改读哪几个 | 按填充画（与线框不符） | `panvk_polygon_mode_corner_input`；`panvk_nir_polygon_mode_gs` |
| 线带按应用给出的顶点序输出，带的奇数号三角形把 poly 对调的两个顶点换回 | 同一个三角形在列表、带与扇里交给硬件的线带相同，线框的像素不取决于三角形在带里的序号。开发板上两种顶点序画出的图像相同，这一项不改变已知用例的结果 | 按读到的顶点序出线；改 poly 的输入拓扑映射（朝向与剔除要靠它保持绕向） | `panvk_polygon_mode_gs.c` 的 `line_strip_input_order`；`panvk_polygon_mode_odd_strip_vertex` |
| 图元重启的索引带由展开内核为每个图元另存一个字节的对调标志，几何着色器按标志换回 | 展开后的图元号跨重启段连续计，段内的奇偶无法由图元号恢复；标志只在线模式画三角形带时存，填充模式与其他拓扑的展开结果不变 | 在线模式下让展开内核不对调（朝向与剔除要靠保持绕向的顶点序）；在重启处补退化三角形把图元号对齐到偶数（改变图元号与 heap 用量，退化三角形会进几何着色器）；把标志的地址放进几何参数缓冲（要改 poly 与其他驱动共用的结构） | `src/panfrost/libpan/geometry.cl` 的 `pan_gs_unroll_restart`；`src/poly/prim.h`；`panvk_polygon_mode_swapped_flags` |
| 朝向占 `VARYING_SLOT_FACE` 并进固定槽掩码 | 一般 varying 从 32 起，槽 24 不与应用可用的槽冲突；不进掩码时槽 24 与 `VAR0` 同偏移 | 另选一个一般 varying 槽 | `panvk_polygon_mode_gs.h`；`bifrost_compile.c` |
| 片元朝向用"能力位编进、sysval 运行时开" | 管线库允许片元着色器与顶点阶段分开编，编译时不知道绘制会不会绑多边形模式几何着色器 | 按管线状态把开关内联成常数 | `panvk_nir_lower_fs_polygon_facing` |
| 替换 `gl_FrontFacing` 时整体替换 uses，不锚在旧值之前 | `nir_def_rewrite_uses_after` 往回找旧定义会穿过块头，读 `gl_FrontFacing` 的程序会触发断言 | 在旧值之前插入选择指令并改写旧定义 | `nir_def_rewrite_uses`；`nir.c` 的 `assert(end)` |

## 平滑线

PanVK 不报 `smoothLines`（`panvk_vX_physical_device.c`），`VK_LINE_RASTERIZATION_MODE_RECTANGULAR_SMOOTH` 不可用。

- 规范要求：平滑线按矩形线的几何画，每个被认为覆盖的像素计算矩形与像素方块相交面积的近似值，乘进 0 号颜色附件的 alpha（"the fragment computes a coverage value that approximates the area of the intersection of the rectangle with the pixel square, and this coverage value is multiplied into the color location 0's alpha value after fragment shading" [参考: ext-src\vulkan-docs\chapters\primsrast.adoc:3304-3320]）。
- Mali 的光栅化没有按覆盖率给线加 alpha 的硬件路径：`src/panfrost/genxml/v10.xml` 里与线有关的只有图元类型与 DCD 的 `Aligned line-ends` 一位，没有平滑或覆盖率的字段。
- 着色器算覆盖率的做法在上游有现成写法：gallium panfrost 在线平滑打开时给片元段加 `nir_lower_poly_line_smooth`（16 个采样）并把帧缓冲强制成 16 采样光栅化，radv 用同一个降低。PanVK 要照做，需要按线光栅化方式（动态状态）另编片元段变体，并在渲染通道一级强制采样数；采样数是渲染通道一级的设置，同一渲染通道里的绘制不能逐次改变，规模也远超一处特性开关。
- 用到它的只有 D3D12 的 `D3D12_LINE_RASTERIZATION_MODE_ALPHA_ANTIALIASED`：D3D12 前端的光栅化描述翻译退回缺省线并记一条（见 [D3D12 动态状态的设计](../../../d3d12/draw/dynamic-state/design.md)），与 vkd3d-proton 在设备不支持时的做法相同。Vulkan 应用在 `smoothLines` 为假时不能请求平滑线（VUID-VkPipelineRasterizationLineStateCreateInfo-lineRasterizationMode-02770 [参考: ext-src\vulkan-docs\chapters\primsrast.adoc:2686-2689]）。

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
