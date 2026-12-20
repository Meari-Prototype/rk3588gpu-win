# 几何着色器模拟的测试

本文件写测试程序 `vkgeom` 的组、判据、在电脑上运行的方法、离线单测、开发板判据与验证记录。

- 文档号：`VK-GTS-GEOM`。

## 测试程序 vkgeom

`mesa\tests\vkgeom\vkgeom.c` 是零依赖的离屏 Vulkan 程序，先用来在电脑的 GPU 上把判据运行通过。画布固定 64×64，颜色附件用 `R8G8B8A8_UNORM`。提交后用 `vkCmdCopyImageToBuffer` 把颜色附件拷进读回缓冲，再逐像素比对。程序是离屏程序，不建窗口与交换链，画面不出现在屏幕上。

程序按组运行，本模块相关的五个选择开关：

| 组 | 选择开关 | 项数 | 覆盖什么 | 详细判据 |
|---|---|---|---|---|
| 几何组 | `-gs` | 24 | 静态与动态形状、实例化（含逐实例属性与它的诊断项）、带索引与重启、四种邻接、间接与带计数的间接、层号、点大小、多边形模式（含平滑线能力检查） | 本文下一节 |
| 变换反馈组 | `-xfb` | 12 | 固定与可变数量、续写、溢出截断、多缓冲、两条与四条流、按字节数绘制、provoking vertex、只有顶点着色器且不写位置、超过 65535 个顶点的一次绘制 | [变换反馈的测试](../transform-feedback/testing.md) |
| 统计组 | `-stats` | 8 | 输入装配两项、`UINT8`/`UINT16`/`UINT32` 索引、几何着色器、片元调用、计算调用、逐位打开 | [管线统计的测试](../pipeline-stats/testing.md) |
| 网格着色组 | `-mesh` | 16 | 网格段的两段模拟、分批、每图元输出、剔除、层号与视口号、共享内存、存储缓冲、跨批大绘制与次序；不进缺省组 | [网格着色模拟的测试](../mesh/testing.md) |
| 任务与网格组 | `-mesh2` | 17 | 任务段写 payload 与派生网格组、任务顺序、payload 上界与原子、4096 个任务；两条间接命令、任务与网格调用数、网格图元生成查询、多视图、条件渲染；不进缺省组 | [网格着色模拟的测试](../mesh/testing.md) |

另有 `-raster`（25 项，判据见[光栅化补齐](../../raster/README.md)各小模块的测试文档）、`-sidefx`（5 项，见[顶点阶段副作用的测试](../vs-side-effects/testing.md)）与 `-tess`（28 项，见[细分模拟的测试](../tessellation/testing.md)）三组。不给选择开关时运行几何、变换反馈、统计、光栅化、副作用与细分六组，共 102 项（24 + 12 + 8 + 25 + 5 + 28）；网格着色组只在给出 `-mesh` 时运行。每项打印一行 `TEST <名字> PASS|FAIL|SKIP`，最后一行的格式是 `RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"`。用法与退出码在 `-h` 里。

### 几何组的 24 项

| 项 | 覆盖什么 | 判据 |
|---|---|---|
| `gs-static` | 静态形状：输出三角形（3 个顶点）、矩形（4 个顶点）、线（2 个顶点） | 三角形按中位三角形逐像素判；矩形按 12×12 方块判；线只判存在 |
| `gs-dynamic` | 动态形状：4 个图元按图元号输出 1、2、3、4 个顶点 | 3 个顶点的是三角形、4 个的是矩形；1 与 2 个顶点构不成图元，该区必须是清屏色 |
| `gs-instanced` | 2 个实例，输出按实例号沿 x 错开 16 像素 | 两个 12×12 方块各就各位，其余是清屏色 |
| `gs-indexed-restart` | `UINT16` 三角形条带带图元重启、`UINT32` 三角形列表 | 条带的两段各画 2 个三角形；跨重启值的三角形不出现（中间是清屏色） |
| `gs-adjacency` | 四种邻接拓扑各 1 个图元：线列表、线条带、三角形列表、三角形条带 | 线段按 14×6 的带判；三角形按真正的三个顶点判（邻接顶点取错就不符） |
| `gs-indirect` | `vkCmdDrawIndirect` 与 `vkCmdDrawIndexedIndirect` 各 1 个图元 | 两个 10×10 方块都画出来 |
| `gs-indirect-inst` | 间接绘制的 `firstInstance`：第一笔非索引命令为 1（第 4 字），第二笔带索引命令为 2（第 5 字）；顶点段把 `gl_InstanceIndex` 的 0.5 NDC（每实例 16 像素）加进位置，几何段取三条边的中点 | 两个中位三角形分别在 (34,8)(44,18)(34,18) 与 (50,8)(60,18)(50,18)（右移 16 与 32 像素）；按 0 取实例号时两笔都落在 (18,8)(28,18)(18,18)，两个判定区都是清屏色 |
| `gs-indirect-count` | `vkCmdDrawIndexedIndirectCount`，`maxDrawCount` 是 2、计数缓冲是 1 | 第一个方块画出，第二个方块的位置是清屏色 |
| `gs-layer` | 几何着色器写 `gl_Layer`，4 层帧缓冲 | 第 i 层只有第 i 个图元的三角形，其余 3 层是清屏色 |
| `gs-points` | 几何着色器写 `gl_PointSize = 8` | 每个点按 7×7 像素判；点大小没生效时只剩 1 像素，判不通过 |
| `gs-inst-attr` | 1 个顶点的点列表、2 个实例，位置与颜色取自逐实例属性（`VK_VERTEX_INPUT_RATE_INSTANCE`，除数 1）；几何段把点扩成 12×12 方块（`inst_vs.vert`、`gs_inst_pt.geom`） | 红块在 (10,14)～(22,26)、绿块在 (38,34)～(50,46)，其余是清屏色。各实例取到同一项时两块叠在一处，另一块的位置是清屏色 |
| `gs-inst-points` | 对照项：同样的点列表、实例数与几何段，位置取自逐顶点属性，顶点段按 `gl_InstanceIndex` 右移 16 像素（`geom_vs.vert`） | 两个蓝块在 (10,38)～(22,50) 与 (26,38)～(38,50) |
| `gs-inst-diag` | 诊断项：取法同 `gs-inst-attr`，顶点缓冲放 4 项，依次画 1、2、4 个实例；顶点段把 `gl_InstanceIndex` 与取到的两个属性原值交给几何段，几何段写进存储缓冲（`inst_diag_vs.vert`、`inst_diag_gs.geom`）。要 `vertexPipelineStoresAndAtomics`，缺时 `skip` | 每次画面上第 i 个实例的方块在第 i 项的位置（红、绿、蓝、黄，中心 (16,20)、(44,40)、(16,48)、(44,12)），其余是清屏色；每次的结论行是 `OK` |

| `gs-polymode-line` | 应用绑了几何着色器时的多边形模式 `LINE`：几何段（`gs_polymode.geom`）不读输入，输出两条条带——左半幅一个矩形（两个逆时针三角形，像素坐标 (4.5,8.5)～(28.5,56.5)）、右半幅一个顺时针三角形 (36.5,8.5) (60.5,8.5) (48.5,56.5)；管线 `VK_CULL_MODE_BACK_BIT`、正面取逆时针。画两笔：顶点段直接接几何段（`[direct]`），三角形域级别 1 的一个补丁经细分接同一个几何段（`[tess]`，没有 `tessellationShader` 时只跳这一笔）。要 `fillModeNonSolid`，缺时 `skip` | 每笔：矩形的四条边与对角线上有颜色，矩形内部离边 2 像素以上是清屏色，右半幅整片是清屏色。按填充画时矩形内部有色（打印 `the triangles were drawn filled`），背面没剔除时右半幅有色（打印 `the back-facing triangle was not culled`） |
| `gs-polymode-point` | 同上的几何段与两笔，多边形模式 `POINT`（点大小 1） | 每笔：矩形的 4 个顶点像素有颜色，左半幅其余像素（顶点 1 像素邻域以外）与右半幅整片是清屏色 |
| `gs-polymode-cw` | 同 `gs-polymode-line` 的几何段，只画顶点段直接接的一笔；管线改为 `VK_CULL_MODE_FRONT_BIT`、正面取顺时针（`VK_FRONT_FACE_CLOCKWISE`）。矩形在屏幕上逆时针，是背面，不剔除；三角形顺时针，是正面，剔除 | 同 `gs-polymode-line`：画出的图像与它相同。剔除位或正面方向读错时矩形被剔掉（`nothing was drawn`）或三角形画出来 |
| `gs-polymode-inv` | 几何段实例化（`gs_polymode_inv.geom`，`invocations = 2`）：0 号调用输出 `gs-polymode-line` 的矩形，1 号调用输出背面三角形；`LINE` 与 `POINT` 各一笔（`[line]`、`[point]`，顶点段直接接），背面剔除、正面逆时针 | 两笔分别同 `gs-polymode-line` 与 `gs-polymode-point` |
| `gs-polymode-switch` | 同一个命令缓冲、同一个渲染通道里依次绑多边形模式 `LINE`、`FILL`、`POINT` 三条管线（同一个几何段 `gs_polymode_ofs.geom`，不剔除），每条画一个三角形；几何段以输入第一个顶点为左上角输出一个 14×40 像素的矩形，三个矩形的左上角是 (4.5,12.5)、(24.5,12.5)、(44.5,12.5)。PanVK 不报 `extendedDynamicState3PolygonMode`，换模式用换管线 | 第一个矩形：两个三角形的边上有颜色，离边 2 像素以上的内部是清屏色；第二个：离边 2 像素以上的内部全有颜色；第三个：4 个顶点像素有颜色，顶点 1 像素邻域以外是清屏色；三个矩形外扩 1 像素以外整幅是清屏色。每个矩形打印一行 `PASS` 或 `FAIL` 与有色的内部像素数。驱动换绑出错、沿用上一笔的模式时，第二个内部空心或第三个内部有色 |
| `gs-polymode-flat` | 没有几何段，多边形模式 `LINE`、不剔除：一个三角形三个顶点的平直颜色依次是绿、蓝、红（`provoke.vert`、`provoke.frag`），provoking 顶点取第一个与取最后一个各一笔（`[first]`、`[last]`）。要 `VK_EXT_provoking_vertex` | 取第一个时三条边整条是绿、取最后一个时整条是红，另两种颜色的像素 0 个，内部清屏色（平直输出取原三角形 provoking 顶点的值） |
| `gs-polymode-adj` | 没有几何段，多边形模式 `LINE`、不剔除：三角形列表邻接与三角形条带邻接各 1 个图元，邻接顶点放在画布下沿附近 | 第 1、3、5 个顶点组成的两个三角形的边上有颜色、内部清屏色；离这两个三角形的边超过 1.5 像素的有色像素 0 个 |
| `gs-polymode-vsxfb` | 没有几何段，顶点段 `xfb_vs_polymode.vert` 把 `gl_Position` 与颜色写进 0 号流输出缓冲（步长 32），多边形模式 `LINE`、背面剔除：左边正面红三角形、右边背面绿三角形。要 `VK_EXT_transform_feedback` | 流输出缓冲前 6 个顶点按绘制次序是两个三角形的位置与颜色，第 7 个没写；查询报写入 2、需要 2；红三角形的边上有红色、内部清屏色，绿色像素 0 个 |
| `gs-polymode-vsxfb-point` | 同 `gs-polymode-vsxfb` 的顶点段、两个三角形与背面剔除，多边形模式改为 `POINT`（点大小 1）。要 `VK_EXT_transform_feedback` | 流输出同样捕获 6 个顶点、第 7 个没写，查询报写入 2、需要 2（按三角形计，被剔除的也算）；红三角形 3 个顶点 ±1 像素内有红色，这 3 个顶点 1 像素邻域以外整幅是清屏色，绿色像素 0 个（被剔除的三角形不出点） |
| `gs-polymode-xfb` | 几何段 `gs_polymode_xfb.geom` 输出一条 4 个顶点的矩形三角形带并把位置写进 0 号流输出缓冲，多边形模式 `LINE`、不剔除。要 `VK_EXT_transform_feedback` | 流输出缓冲前 6 个顶点依次是 (左上, 左下, 右上)、(左下, 右下, 右上)，第 7 个没写；查询报写入 2、需要 2；图像按 `gs-polymode-line` 的判据（左半幅矩形的边、内部清屏色，右半幅清屏色） |
| `gs-polymode-smoothlines` | 能力检查，不绘制：读 `VkPhysicalDeviceLineRasterizationFeaturesKHR`（设备有 `VK_KHR_line_rasterization` 或 `VK_EXT_line_rasterization` 时），打印 `rectangularLines`、`bresenhamLines`、`smoothLines`、`stippledSmoothLines` 一行。只在 `VkPhysicalDeviceDriverProperties.driverID` 为 `VK_DRIVER_ID_MESA_PANVK` 时判定，不按设备名或驱动名认驱动；别的驱动记 `SKIP` 并写出 `driverID` 的取值（别家有硬件路径或模拟时报 `VK_TRUE` 是合规的）。两个扩展都没有时记 `SKIP`。不要 `geometryShader` | `smoothLines` 为 0。PanVK 不报它的依据见[线框与点填充的设计](../../raster/fill-mode/design.md#平滑线)：Mali 的光栅化没有按覆盖率给线加 alpha 的硬件路径，PanVK 也没有在片元段里模拟。报 1 时 `FAIL`，打印取值与这条依据 |

`gs-inst-attr` 错而 `gs-inst-points` 对时，问题在逐实例属性的取数，见[排障](troubleshooting.md)。两项都错时先查 1 个顶点的点列表与实例化本身。

### 诊断项 gs-inst-diag 的输出

三次绘制的行前缀分别是 `gs-inst-diag-1`、`gs-inst-diag-2`、`gs-inst-diag-4`。1 个实例的那一次标定"每个实例被几何段见到几次"，记作 k：实现可以多执行几何段，例如按输出顶点重新执行，k 因实现而异（电脑上的两台设备是 1）。每次先逐实例打印一行，再打印一行结论：

```
    gs-inst-diag-2: instance 1: geometry stage saw it 1 time(s), gl_InstanceIndex 1, primitive 0, pos (0.3750,0.2500) col (0.157,0.784,0.275) = element 1 (want 1), square present
    gs-inst-diag-2: 2 instance(s), 2 geometry stage record(s) (want 2 x 1), verdict OK
```

逐实例那一行的各项：几何段见到这个实例号几次；几何段收到的 `gl_InstanceIndex`；取到的位置与颜色按位等于顶点缓冲第几项（不等于任何一项时是 -1）；画面上这个实例的方块在不在（看方块中心的像素）。几何段从没见到某个实例号时，这一行写 `the geometry stage never saw gl_InstanceIndex <i>`。槽号不小于实例数的记录另打一行 `slot <s>: ...`，只会来自错的实例号。

结论行的取值：

| 结论 | 条件 | 说明 |
|---|---|---|
| `OK` | 每个实例见到 k 次、实例号对、取到自己那一项、方块都在，画面判定也过 | 逐实例属性在几何路径上正确 |
| `ATTRIBUTE` | 几何段的记录共 n×k 条，每个实例见到 k 次、实例号对，取到的不是自己那一项 | 逐实例属性取错；行内写出哪个实例取到了第几项 |
| `INSTANCE-ID` | 记录共 n×k 条，分到各实例号的次数不对 | 实例号错，例如都是 0 |
| `MISSING-PRIMITIVE` | 记录少于 n×k 条 | 有实例没有执行到几何段 |
| `RASTER` | 几何段收到的数据都对，画面上缺方块 | 几何段之后的输出丢了 |
| `UNKNOWN` | 以上都不是，或 1 个实例的那一次没有记录（没有标定） | 看逐实例那几行 |

### 跳过规则

设备报的 `geometryShader` 是 `false` 时，`-gs` 组除 `gs-polymode-smoothlines` 以外的 23 项全记 `skip` 并写原因，`gs-polymode-smoothlines` 仍然判定，退出码 0（开发板上设 `RK_VK_GS=0` 时就是这样）。设备没有 `VK_KHR_draw_indirect_count` 时只跳过 `gs-indirect-count`；没有 `shaderTessellationAndGeometryPointSize` 时只跳过 `gs-points`；`vertexPipelineStoresAndAtomics` 是 `false` 时只跳过 `gs-inst-diag`。点大小上限 `pointSizeRange[1]` 小于 8 时也只跳过 `gs-points`；`maxFramebufferLayers` 小于 4 时只跳过 `gs-layer`；`fillModeNonSolid` 是 `false` 时只跳过画图的 `gs-polymode-*` 十项；没有 `VK_EXT_provoking_vertex` 的 `provokingVertexLast` 时只跳过 `gs-polymode-flat`，没有 `VK_EXT_transform_feedback` 时只跳过 `gs-polymode-xfb`、`gs-polymode-vsxfb` 与 `gs-polymode-vsxfb-point`。缺能力时 `gs-points` 的着色器模块与管线不建；层数不足时 `gs-layer` 的帧缓冲按 1 层建。两组都不发绘制，跳过时校验层不报错。

`-xfb` 与 `-stats` 的跳过规则见各自 testing 文档。运行全部组时，缺某项能力只影响依赖它的那几项，其余照运行。

## 离线单测

单测把 GLSL 编好的 SPIR-V 以头文件嵌进测试程序，经 `spirv_to_nir`、本模块的降低与 v10 编译，断言：

- 本模块该降的内部指令降干净，只剩留给 sysval 的几条；
- 拿替身值降掉那几条之后，一条 `*_poly` 内部指令都不剩；
- 各段编出非空二进制。静态形状的主 GS 允许为空：poly 的静态拓扑优化会把它整个折掉，绘制时按空二进制不派发。

用例覆盖动态形状（三角形带、数目按输入变化）、静态形状（点、线带、固定三角形带、静态索引缓冲）、`invocations = 4`、两条流，以及带流输出的固定与可变数量两种；带流输出的用例核对 rast 的每个 `store_global` 都在条件为 `load_shader_output_pan & 1` 的 if 里，不带流输出时核对 rast 没有 `store_global`。软件顶点着色器另有两个用例：按驱动的次序降低后程序里没有取视口 sysval 的指令；只写常量 `gl_Position` 的程序按驱动次序写进缓冲的是原值，按旧次序写进的是开发板上读到的像素坐标。

补丁输入（[设计](design.md)"VK-GTS-GEOM-PATCH 补丁输入"）的离线用例：

- `panvk_passthrough_gs_test` 的 `pass gs patch 3 xfb`、`pass gs patch 4 xfb`、`pass gs patch 32 xfb`：直通几何着色器的键输入图元是补丁、控制点数 3、4、32，生成的 NIR 输入图元是 `MESA_PRIM_PATCHES`、`vertices_in` 与 `vertices_out` 都是控制点数、输出点；3 与 4 个控制点时依次读控制点 0～N-1；带流输出，经 poly 拆四段（补丁取顶点的一支）并按 v10 编出。
- `panvk_passthrough_gs_test` 的 `test_patch_xfb_patch_accounting`：3、4、32 控制点补丁直送流输出的直通几何着色器经 poly 拆段后 `poly_gs_info::patch_vertices` 是控制点数，pre-GS 的 `static_count` 是 `(1,0,0,0)`、没有 `(N,0,0,0)`，即按整补丁记账；同一程序去掉 `info.internal`（模拟应用的几何着色器以补丁为输入）时仍是 `(3,0,0,0)`，按点记账。写入顶点数按 pre-GS 的算式（`poly_xfb_buffer_prims_fit`，步长 24）：3 控制点、剩 8 个顶点、提交 3 块 → 6；4 控制点、剩 7 个、提交 2 块 → 4；三角形列表剩 8 个、提交 3 个 → 6（与改前相同）；按点记账时同一缓冲写 8 个点；`gts_patch_so_full` 的 120 字节缓冲、输出末端 24、提交 2 块 → 3。
- `panvk_cmd_gs_params_test` 的 `test_patch_vertices_mismatch`：动态控制点数与几何着色器的输入补丁大小为 3/4、4/3、0/3 时回 `PANVK_GS_DIRECT_PATCH_VERTICES`、取值是动态控制点数，3/3 照画，三角形列表不核。
- `panvk_polygon_mode_gs_test` 的 `test_app_gs_index_range`：3 控制点补丁 3P 个顶点按 P 个补丁算，线模式变体的索引值上界 5368709128 与三角形列表相同（改前补丁按 0 个图元少估，并打印 `Invalid decomposition primitive!`）。
- `panvk_cmd_gs_params_test` 的 `test_patch_list`：直接绘制的参数缓冲按"顶点数 / 补丁控制点数"算输入图元数（7 顶点 3 控制点 2 实例 → 每实例 2 个；64 顶点 32 控制点 → 2 个；不足一个补丁与控制点数 0 → 0 个），`input_topology` 仍记补丁，rast 的索引数随之；`test_topology_and_shapes` 的补丁列表一项按每补丁 3 个控制点核对。
- `panvk_cmd_gs_params_test` 的 `test_setup_patch_prims`：间接绘制的 setup 内核在主机上的等价算法（`poly_decomposed_prims_for_vertices_with_tess` 加 `poly_geometry_params_set_grid`）：3 控制点 12 顶点 → 每实例 4 个图元、正好用完 12 个顶点；4 控制点 14 顶点 → 3 个、用 12 个；探针 `gts_patch_indirect` 的参数 7 顶点 1 实例 3 控制点 → 2 个；控制点数 0 → 0 个；三角形列表、三角形带、线列表与点列表在四种形状下的网格、输入图元数与 rast 数量与 `poly_geometry_params_set_draw` 逐字节相同。`test_setup_args` 核对入参的 `verts_per_patch`：补丁时原样交出，其余拓扑写 0，到这个字段为止共 `PANVK_GS_SETUP_ARGS_SIZE`（92）字节。
- `d3d12_indirect_test` 的 `case_exec_untessellated_patch`（D3D12 一侧）：拓扑类型为补丁、没有细分的管线状态经 `DRAW` 与 `DRAW_INDEXED` 签名各录一次间接绘制，不写跳过的原因，不进出错态。
- `d3d12_gfx_shader_compile_test` 的 `case_geometry_patch_input`（D3D12 一侧）：翻译库译出的补丁输入几何段经 D3D12 编译入口编成三段。

带内存副作用的用例核对[副作用的执行条件](design.md#副作用的执行条件)：应用的写全部留在主 GS、每条套在越界线程条件里，count 段与 rast 段一条不剩。逐个用例核对：

- 用例 `gs_sidefx`：两条存储缓冲写、一条图像写、两条原子（一条结果用到）。三条存储与图像写连同两条原子都留在主 GS、套在越界线程条件里，rast 段里应用的写一条不剩。
- 用例 `gs_sidefx vkgeom`：`mesa/tests/vkgeom/sidefx_gs.geom` 的原样副本（逐字节相同），真实用例里的存储缓冲写与原子。
- 用例 `sidefx global`：往 SPIR-V 的几何着色器上插 `store_global` 与 `global_atomic`，这是驱动把描述符写降下来之后的形态；核对插的三条写（一条存储、一条结果没用到的原子、一条结果被另一条存储用到的原子）都在主 GS 的越界线程条件里、rast 段一条不剩，并把各段编一遍。
- 用例 `writes in main *`（`test_gs_writes_in_main_only`）：往动态形状与三种静态形状的用例里各插同样三条写，核对它们都在主 GS、套在越界线程条件里，rast 段一条内存写不剩；带写的静态形状主 GS 不再为空，按 v10 编出非空二进制。

用例 `gs mutable ssbo`（`test_gs_mutable_ssbo`）核对[应用的内存写只在主 GS 生效](design.md#应用的内存写只在主%20GS%20生效)里主 GS 的部分：

- 输入是 CTS `dEQP-VK.binding_model.mutable_descriptor.single.storage_buffer.update_copy.mutable_source.host_only_source.pool_expand_types.pre_update.no_array.geom` 的几何着色器，原文取自开发板运行这条用例写出的日志（`poly_shaders/gs_mutable_ssbo.spvasm`）。
- 存储缓冲的访问按 v10 驱动的形态降：描述符换成常数的资源句柄，地址格式是 `vec2_index_32bit_offset`，降出 `load_ssbo`、`store_ssbo`、`ssbo_atomic_swap`（比较交换）与 `ssbo_atomic`（加 1）。其它带内存写的用例用的是 deref 形式或 `store_global`，测不到 `store_ssbo`。
- 拆段之前：`store_ssbo`、`ssbo_atomic_swap`、`ssbo_atomic` 各 1 条。
- 主 GS：三类各 1 条，都在越界线程条件里；比较交换、写回与加 1 在同一遍里执行。
- rast 段：三类都是 0 条，一条内存写都不剩。
- 形状仍是动态：发出顶点在比较交换的分支之后，poly 判形状时分支汇合处还留着两边取值相同的 phi，数不出常数个索引。
- 没有 count 段（`count_words` 为 0）：这个着色器每次调用发出固定数量。
- 主 GS、pre-GS、rast 按 v10 编出非空二进制。

主 GS 少一条写、某条不在越界线程条件里、或 rast 段还留着写时，这个用例各报一行断言失败，行内写三类的实际条数（`the main GS has`、`main GS writes outside the thread grid test`、`the rast program keeps` 开头）。设 `PANVK_TEST_DUMP_NIR=1` 时它把主 GS 与 rast 段的 NIR 打到标准输出。

用例 `gs count ssbo` 与 `gs count ssbo xfb`（`test_gs_count_segment_writes`）核对同一节里 count 段的部分：

- 输入是发出数量随输入变的两份几何着色器（`gs_dynamic` 不带流输出，`gs_xfb_dynamic` 带流输出），count 段存在。开发板实测的那份着色器没有 count 段；这两份着色器的开头插了与它同形态的三条存储缓冲访问：`ssbo_atomic_swap` 把一个字从 0 换成 1，换成功的分支里一条 `store_ssbo`，再一条结果没有使用者的 `ssbo_atomic`。
- 主 GS：三类各 1 条。
- count 段：三类都是 0 条；poly 自己的数量写还在，每个 count 字一条：不带流输出时是 `global_atomic`，带流输出（有前缀和）时是 `store_global`。
- rast 段：三类都是 0 条。
- count 段按 v10 编出非空二进制。

poly 不去掉 count 段里应用的写时，这两个用例各报 `the count program keeps 1 store_ssbo, 1 ssbo_atomic_swap and 1 ssbo_atomic; draws that dispatch it run them once more`。设 `PANVK_TEST_DUMP_NIR=1` 时它们把 count 段的 NIR 打到标准输出。结果仍被用到并影响数量的原子没有用例：rast 段里它的结果从转交区读回，count 段里按设计留下、派发 count 段的绘制里比主 GS 多执行一遍（已知限制）。

用例 `gs atomic result`（`test_gs_atomic_result`）核对[原子返回值的转交](design.md#原子返回值的转交)：

- 输入是 CTS `dEQP-VK.glsl.opaque_type_indexing.atomic_counter.uniform_geometry` 的几何着色器（Program: geom），原文取自开发板单条重新运行这条用例写出的 qpa 日志（`poly_shaders/gs_atomic_index.spvasm`）：对 `counter[index0..3]` 各做一次 `atomicAdd(…, 1)`，下标来自 uniform 块，返回值写到 location 0～3 的 flat 输出。开发板实测：rast 把四个原子都换成 0 时，64 次调用的返回值全是 0。
- uniform 缓冲与存储缓冲的访问按 v10 驱动的形态降成 `load_ubo` 与 `ssbo_atomic`。
- poly 给出每次调用 4 个字的转交区（`atomic_result_words` 为 4）。
- 主 GS：4 条 `ssbo_atomic`，每条的返回值各由一条 `store_global` 写进转交区，4 个地址互不相同。
- rast 段：`ssbo_atomic` 与内存写都是 0 条，`load_global` 4 条；location 0～3 的输出（`VARYING_SLOT_VAR0`～`VAR3`）的 x 分量不是常量。
- 不打开转交（gallium 的调用方式，直接调 `poly_nir_lower_gs`）：`atomic_result_words` 为 0，rast 没有 `load_global`，四个输出是常量。
- 主 GS 与 rast 按 v10 编出二进制。

把 `panvk_nir_lower_gs.c` 里的 `forward_atomic_results` 改回假时，这个用例报 7 行断言失败，其中四行是 `rast output VARYING_SLOT_VARn found 1, constant 1; want the atomic result read back`，即修改之前的行为。

单测 `panvk_cmd_gs_params` 的 `test_atomic_results_size` 核对直接绘制的转交区大小 = 调用数 × 每次调用的字数 × 4 字节：开发板实测的形状（点输入、64 个点、1 个实例、每次调用 4 个字）为 1024 字节，字数为 0 时为 0，另有三角形带 3 个实例与线列表大字数两例；`test_overflow` 补一例 2^30 次调用 × 4 个字，超过 32 位，返回 `PANVK_GS_DIRECT_ATOMIC_RESULTS`，取值 2^32。

核对"没有副作用的几何着色器生成的 rast NIR 逐字不变"：设环境变量 `PANVK_TEST_DUMP_NIR=1` 运行 `panvk_nir_lower_poly_test`，它把每个用例的 rast NIR 打到标准输出；改动前后各导出一次，逐个用例比较。

用例文件在 `src/panfrost/vulkan/tests/poly_shaders/`，每个文件头写了编译命令与生成头文件的命令。

单测 `panvk_cmd_gs_params` 的 `test_vertex_tiler_stages` 核对屏障按哪条子队列等：顶点/分块子队列的阶段掩码含几何着色器、细分两段、顶点着色器、输入装配、间接参数与变换反馈，不含片段、计算、传输与主机；`NONE`、`TOP_OF_PIPE`、`BOTTOM_OF_PIPE` 与 `ALL_*` 这类合成位由运行时先展开，不在掩码里。输入含 CTS 图像读操作那条屏障的源阶段（几何着色器，`0x40`）与目的阶段（传输，`0x1000`）。

单测 `panvk_passthrough_gs` 的 `test_vs_chain_criteria` 核对[绑定判据与软件变体判据](design.md#绑定判据与软件变体判据是同一个算式)对得上，不编译着色器：

- 只用邻接拓扑的管线（打开 `geometryShader`，没有几何着色器与细分，不带流输出，不打开 `fillModeNonSolid`，顶点着色器不写内存）：`VkPrimitiveTopology` 的 11 个取值各核一遍，四种邻接拓扑绘制时要绑直通几何着色器，编译时必须编软件变体。
- 全组合：三个能力位、流输出、写内存与 11 种拓扑，凡绘制时要绑的，编译时都要编。多视图与写不写位置不是判据的输入。
- 没打开 `geometryShader` 时，邻接拓扑不绑直通几何着色器；其余用途也都不成立时不编软件变体。

单测 `panvk_nir_lower_poly` 的 `test_tess_variants_needed` 逐项核对顶点着色器与域着色器两个软件变体的编译判据。

单测 `panvk_polygon_mode_gs` 核对[应用几何着色器的多边形模式变体](design.md#应用几何着色器的多边形模式变体)：

- `test_app_gs_pure`：要不要编变体（驱动内部的直通几何着色器不编）、条带三角形的绕向次序、变体的最多输出顶点数、线带每条换出条带的顶点数（4），以及按三角形判剔除距离的纯函数（两个端点在外、第三个顶点在内的三角形不剔除；8 个剔除距离里有一个在三个顶点上都在外时剔除）。
- `test_app_gs_index_range`：光栅化段的索引放不放得下 32 位。期望值由 Python 按 poly 的算式计算：每实例 2^27 + 1 个三角形、3 个实例时，输出 4 个顶点的三角形带（跨度 4、每图元 5 个索引槽）放得下；它的线模式变体（跨度 8、每图元 10 个索引槽）索引数 4026531870 放得下、索引值上界 5368709128 放不下，返回 `PANVK_GS_DIRECT_INDEX_VALUE`，`panvk_gs_fill_direct_params` 同样拒绝；实例数 1 时放得下；每图元 40 个索引槽时索引数 16106127480 先放不下；静态形状不判索引值。
- `test_app_gs_lowering`：线带、线段列表、点三种输出，四种剔除模式与两种正面方向，替身代进后折成常数，核对换出顶点的次序、位置、属性与朝向；按驱动同序拆段、按 v10 编译，7 个顶点的条带每图元的索引槽数是线带 25、线段列表 45、点 15，索引值跨度是 32、32、16；不写位置与写 16 位输出的几何着色器并不进去，返回的原因、槽号与位宽分别是 `NO_POSITION`（槽 0）与 `BIT_SIZE`（槽 `VAR2`、16）。
- `test_app_gs_cull_distance`：一个剔除距离，7 个顶点的插值量 0 0 0 1 | 0 1 0：第一个三角形三个顶点都在外，剔除；另两个三角形各有一个顶点在内，不剔除，换出 8 个顶点、2 条线带，每个顶点的剔除插值量是 1.0；同一个槽里写浮点与整数的两个分量各按自己的类型写回。

## 在电脑上运行

1. 编 x64 版，同时运行校验层：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate -Src mesa\src\mesa-s13gs
   ```

   结果：末行 `BUILD-TESTS PASS arch=x64 programs=13 warnings=0 machine=X64`，且 `vkgeom.exe --validate -t 10000` 一行是 `exit 0；VALIDATION errors=0 warnings=1`。那 1 条 warning 是系统的 OBS 层清单重复，其它几个 Vulkan 程序也有。

2. 编 ARM64 版：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch arm64 -Src mesa\src\mesa-s13gs
   ```

   结果：`BUILD-TESTS PASS arch=arm64 programs=13 warnings=0 machine=ARM64`。

3. 在两个设备上各执行一次：

   ```
   mesa\tests\out\x64\vkgeom.exe --validate -d 0
   mesa\tests\out\x64\vkgeom.exe --validate -d 1
   ```

   结果：两次都是 `VALIDATION errors=0 warnings=1 perf=0`、`RESULT pass=55 fail=0 skip=1 exit=0`。跳过的 1 项是 `raster-sloc-16`：两台设备的 `framebufferColorSampleCounts` 都是 `0xf`，没有 16 倍采样。只运行一组时加 `-gs`、`-xfb` 或 `-stats`，期望的 `pass` 分别是 12、9、7。

> 注意：`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序，程序启动时先打印每台设备的 `geometryShader` 与点大小支持情况。缺省取第一个支持 `geometryShader` 的设备。

查不通过的原因时加 `-v` 打整幅判定图（`' '` 不判、`'.'` 对、`'#'` 错），加 `-o <目录>` 把每张读回图存成 BMP。

## 判据怎么算

- 顶点用像素坐标给：x 向右、y 向下，与读回图像的行号一致。位置取像素中心（`i+0.5`）或像素边界（整数），避免 0.5 像素的取整歧义。
- 几何段计算出的形状与程序算的期望用同一套算式，因此判的是着色器输出，不是手算的数。
- 矩形与点判"内缩 1 像素的方块"里的每个像素；三角形判"到三条边都 ≥1 像素"的像素。靠近形状边界 1 像素内的像素不判。
- 所有形状以外的像素必须是清屏色。跨图元重启的三角形、被计数缓冲拦掉的绘制都会落在这些区域里，因此它们没画出来才能过。
- 1 像素宽的线不逐像素判：线的覆盖规则属光栅化，各实现可能在相邻像素取点。只判该行 90% 的列有颜色，且中线上下 2～3 行是清屏色。

## 写测试着色器的三条硬性规则

- 几何段里要读输入图元号时用 `gl_PrimitiveIDIn`。同一个名字 `gl_PrimitiveID` 在几何段是写给片元段的输出，读它得到未定值。读错时输出顶点数算成 0，整组什么都画不出来。
- 输出的 varying 在每个 `EmitVertex` 前重写一次。只在第一个顶点前写一次时，实测只有第一个顶点带上颜色，其余顶点是黑的，屏幕上表现为沿图元渐变的颜色。
- 几何段没有实例号内置变量，实例号要由顶点段加进位置或经 varying 传过去。

## 开发板测试

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。那一步写了 `Arches = @('arm64', 'x64')`：`vkgeom` 只有这两个架构的程序，x86 的程序表里没有它，按架构展开时只在 arm64 与 x64 上运行。

| 测试 | 命令 | 判据 |
|---|---|---|
| 几何组 | 驱动包根目录的 `vkgeom.exe -gs` | `RESULT pass=24 fail=0 skip=0 exit=0`；`gs-polymode-flat`、`gs-polymode-adj`、`gs-polymode-xfb`、`gs-polymode-vsxfb`、`gs-polymode-vsxfb-point`、`gs-polymode-smoothlines` 六项 `PASS`（按项名判，不按与上一包比出的新增项判），`gs-polymode-smoothlines` 一行打印 `smoothLines=0`；`gs-inst-diag` 的三行结论都是 `verdict OK`；`gs-polymode-line` 与 `gs-polymode-point` 的 `[direct]`、`[tess]` 两笔、`gs-polymode-inv` 的两笔与 `gs-polymode-switch` 的三个矩形都是 `PASS`，驱动日志没有 `drawn filled: the bound application geometry shader has no polygon mode variant` 与 `drawn filled: with the` |
| 变换反馈组 | 驱动包根目录的 `vkgeom.exe -xfb` | `RESULT pass=12 fail=0 skip=0 exit=0` |
| 统计组 | 驱动包根目录的 `vkgeom.exe -stats` | `RESULT pass=8 fail=0 skip=0 exit=0` |
| 全部组 | 驱动包根目录的 `vkgeom.exe` | `fail=0`；`-raster` 与 `-sidefx` 两组的跳过项按各自的测试文档判 |
| 几何着色器写图像后的屏障 | CTS `dEQP-VK.synchronization.timeline_semaphore.device_host.*read_image_geometry.image_64x64x8_r32_sfloat`、`synchronization2` 同名组，以及 `dEQP-VK.synchronization.op.single_queue.fence.write_image_compute_read_image_geometry.image_64x64x8_r32_sfloat` | 两组各 8 条与栅栏 1 条都是 `Pass` |
| 几何着色器读写可变描述符里的存储缓冲 | CTS `dEQP-VK.binding_model.mutable_descriptor.single.storage_buffer.*` 整组 | `.geom` 的 30 条（`update_copy` 24 条、`update_write` 6 条）都是 `Pass`，整组没有 `Fail` |
| 几何着色器把原子返回值经输出交出 | CTS `dEQP-VK.glsl.opaque_type_indexing.atomic_counter.*_geometry` 4 条，单条运行；`dEQP-VK.tessellation.invariance.*` 与 `dEQP-VK.geometry.*` 整组 | 4 条都是 `Pass`；曲面细分不变性与几何两组与上一包相比没有新增失败 |
| 能力关掉时 | 设 `RK_VK_GS=0` 再运行 `vkgeom.exe -gs` | 除 `gs-polymode-smoothlines` 以外的 23 项都是 `SKIP`，原因写着缺几何着色器；`gs-polymode-smoothlines` `PASS`；`RESULT pass=1 fail=0 skip=23 exit=0` |
| 与其它程序一起 | 回归脚本 `run-stage2-t4b.ps1` | 与上一包相同；`vkgeom` 不进回归脚本 |

开发板只看 ARM64 版。渲染全部离屏，不进屏幕，因此不涉及闪烁规则。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 未上板：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 几何组 9 项全过，两次都是 `RESULT pass=9 fail=0 skip=0 exit=0`、`VALIDATION errors=0 perf=0` |
| 2026-10-28 | 未上板：同上两台设备 | 全部组 25 项全过，两次都是 `RESULT pass=25 fail=0 skip=0 exit=0`、`VALIDATION errors=0 perf=0`；`stats-fs` 的片元调用两台设备不同（156 与 168），按范围判 |
| 2026-11-01 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `gs-inst-attr` 与 `gs-inst-points` 后，`-gs` 两次都是 `RESULT pass=11 fail=0 skip=0 exit=0`；不给选择开关的五组 55 项两次都是 `RESULT pass=54 fail=0 skip=1 exit=0`（跳过 `raster-sloc-16`），`VALIDATION errors=0 warnings=1 perf=0` |
| 2026-11-01 | 0.0.1101.815 | CTS `dEQP-VK.geometry.instanced` 12 条 `Fail`：实例数 2、4、8 全错，实例数 1 全过，例如 `draw_2_instances_1_geometry_invocations` 的 `difference = 7.72532, threshold = 0.01`；`draw.*.basic_draw.draw_indirect` 带邻接图元的 3 条多命令用例画错。原因见[排障](troubleshooting.md) |
| 2026-11-01 | 0.0.1101.1055 | 除数 1 改成 `1D POT Divisor`、移位 0 之后仍错：CTS `dEQP-VK.geometry.instanced` 实例数 2、4、8 的 12 条 `Fail`、实例数 1 的 4 条 `Pass`；`vkgeom -gs` ARM64 与 x64 都是 `RESULT pass=10 fail=1 skip=0`，`gs-inst-attr` 的绿块位置全是清屏色（`px(39,35) got 20,20,30,255 want 40,200,70,255`，100 个像素），`gs-instanced` 与 `gs-inst-points` 通过 |
| 2026-11-01 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `gs-inst-diag` 后，`-gs` 两次都是 `RESULT pass=12 fail=0 skip=0 exit=0`，诊断项每个实例见到 1 次，三行结论都是 `verdict OK`；五组 56 项两次都是 `RESULT pass=55 fail=0 skip=1 exit=0`（跳过 `raster-sloc-16`），`VALIDATION errors=0 warnings=1 perf=0`。软件顶点着色器的逐实例属性改成按顶点号取之后，单测 `panvk_nir_lower_poly` 离线编出的指令是 `LD_ATTR_IMM.v2.f32 … ^r61, ^r61`（顶点号操作数换成了实例号），逐顶点绑定时仍是 `^r0, ^r61` |
| 2026-11-25 | 未上板：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 加 `gs-polymode-line` 与 `gs-polymode-point` 后，`-gs` 两次都是 `RESULT pass=14 fail=0 skip=0 exit=0`，新两项的 `[direct]`、`[tess]` 四笔都是 `PASS`（线框 212 与 189 个有色像素，点 4 个；矩形内部与右半幅 0 个），`-gs --validate` 两次都是 `VALIDATION errors=0`；四条管线临时改成 `FILL` 且不剔除时两项四笔都 `FAIL`，打印按填充画与没剔除两种原因 |
| 2026-11-25 | 未上板：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 加 `gs-polymode-cw`、`gs-polymode-inv` 与 `gs-polymode-switch` 后，`-gs` 两次都是 `RESULT pass=17 fail=0 skip=0 exit=0`，`-tess` 两次都是 `RESULT pass=28 fail=0 skip=0 exit=0`；`gs-polymode-switch` 三个矩形的内部有色像素在 407 个中依次是 33（线框的对角线）、407、0 |
| 2026-11-26 | 未上板：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 加 `gs-polymode-flat`、`gs-polymode-adj` 与 `gs-polymode-xfb` 后，`-gs` 两次都是 `RESULT pass=20 fail=0 skip=0 exit=0` |
| 2026-11-26 | 未上板：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 加 `gs-polymode-vsxfb` 后，`-gs` 两次都是 `RESULT pass=21 fail=0 skip=0 exit=0`，`-xfb` 两次都是 `RESULT pass=11 fail=0 skip=0 exit=0` |
| 2026-11-26 | 未上板：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 加 `gs-polymode-vsxfb-point` 后，`-gs` 两次都是 `RESULT pass=22 fail=0 skip=0 exit=0`，`-xfb` 两次都是 `RESULT pass=11 fail=0 skip=0 exit=0` |
| 2026-11-27 | 30.0.1127.1549 | 通过：ARM64 与 x64 的 `-gs` 都是 `RESULT pass=22 fail=0 skip=0 exit=0`（`Mali-G610 MC4`），`gs-polymode-flat`、`gs-polymode-adj`、`gs-polymode-xfb`、`gs-polymode-vsxfb`、`gs-polymode-vsxfb-point` 都是 `PASS`，`gs-polymode-xfb` 一行 `212 coloured pixel(s), 0 inside the rectangle, 0 in the back-facing triangle half`；`-tess` `pass=28 fail=0`，`-xfb` `pass=11 fail=0`。这是带多边形模式余项修复的驱动第一次上板运行 `vkgeom` |
| 2026-11-29 | 30.0.1129.20 | 通过：两个架构的 `-gs`、`-tess`、`-xfb` 读数与 30.0.1127.1549 逐项相同（22/0、28/0、11/0） |
| 2026-11-29 | 未上板：NVIDIA GeForce RTX 4070 SUPER | 加 `gs-polymode-smoothlines` 后 `-gs` 是 `RESULT pass=22 fail=0 skip=1 exit=0`：新项 `SKIP (driverID=4 is not VK_DRIVER_ID_MESA_PANVK (20): …)`；`-tess` `RESULT pass=28 fail=0 skip=0 exit=0`，`-xfb` `RESULT pass=11 fail=0 skip=0 exit=0` |
| 2026-11-02 | 0.0.1102.407 | CTS `synchronization2.timeline_semaphore.device_host` `Passed 600/956`、`Failed 8/956`，`synchronization.timeline_semaphore.device_host` `Passed 601/957`、`Failed 8/957`；两组失败的 8 条相同，都是读阶段为几何着色器、图像为 `image_64x64x8_r32_sfloat` 的 `Fail (Memory contents don't match)`。栅栏组 `write_image_compute_read_image_*.image_64x64x8_r32_sfloat` 读阶段为顶点、片段、计算、间接计算的 4 条 `Pass`，几何着色器的 1 条同样失败。原因是屏障的阶段换算缺几何着色器，见[排障](troubleshooting.md) |
| 2026-11-02 | 0.0.1102.512 | 顶点/分块子队列的阶段掩码加几何着色器与细分两段之后：`synchronization2.timeline_semaphore.device_host` 通过 608/956、失败 0，`synchronization` 同名组通过 609/957、失败 0；栅栏同步 `write_image_compute_read_image_*.image_64x64x8_r32_sfloat` 5 条通过、2 条不支持，二维对照 `image_128x128_r8g8b8a8_unorm` 通过；`synchronization.op.single_queue` 与 `synchronization2.op.single_queue` 中带几何着色器的用例共 3824 条，失败 0。`vkgeom` ARM64 与 x64：几何组 12 项全过，`raster-vport-oor` 仍失败（已知项，见光栅化的视口测试），细分 20 项跳过（设备不报细分） |
| 2026-11-12 | 30.0.1112.1216 | 拆段时应用的外部内存写从主几何着色器与计数段去掉之后：CTS `binding_model.mutable_descriptor.single.storage_buffer.*.geom` 30 条，4 个进程并行与逐条单独两遍都 `Pass`（此前 `expected 2 and found 1`）；`storage_buffer` 整组 360 条 `Pass` 180、`NotSupported` 180，没有失败 |
| 2026-11-19 | 30.0.1119.2102 | 原子返回值经转交区交给 rast 段之后：CTS `glsl.opaque_type_indexing.atomic_counter.*_geometry` 4 条单独运行两遍都 `Pass`（上一包 `Fail`）；`tessellation.invariance.*` 与 `geometry.*` 共 391 条整组运行，`Pass` 383、`NotSupported` 8，与前两次运行相比没有变差的用例 |
