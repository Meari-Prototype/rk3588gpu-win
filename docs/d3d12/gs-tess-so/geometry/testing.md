# 几何着色器的测试

上级：[几何着色器](README.md)。步骤与理由见 [design.md](design.md)。

## 电脑上的检查

几何段没有单独的可执行文件：用例在 `d3d12` 套件的既有单测里，按入口分在下面几个可执行文件。

| 单测名 | 可执行文件 | 覆盖内容 |
|---|---|---|
| `D12-GTS-GEOM`（对象） | `d3d12_shader_test` 的 `case_geometry_shader` | `pfnCreateGeometryShader` 建成几何对象：种类 2、程序版本、代码副本、两组签名条目各 2 项、建成行 `gs_6_0`；`pfnCalcPrivateShaderSize` 的私有大小与两组条目相符；销毁后存活着色器计数归 0 |
| `D12-GTS-GEOM`（DDI 表） | `d3d12_shader_test` 的 `case_ddi_contract` | `d3d12_ddi_area_pipelines` 的表里 `pfnCreateGeometryShader` 与 `pfnCreateGeometryShaderWithStreamOutput` 都已换成实现；带流输出的两项在设备核心表下标 20、21 |
| `D12-GTS-GEOM`（翻译） | `d3d12_shader_dxil_test` 的 `case_gfx_geometry`、`case_gfx_stage_kind` | 三份 DXIL 几何程序各译出一份 SPIR-V，执行模式为 `Geometry`，输出顶点数与程序一致；表外种类被拒绝，原因串写 `pixel 0, vertex 1, geometry 2, hull 3, domain 4, mesh 13 and amplification 14`（外壳、域、网格与放大由同一入口接受，归[外壳与域着色器](../tessellation/testing.md)与[网格与放大着色器](../../advanced/mesh-shaders/testing.md)） |
| `D12-GTS-GEOM`（写视口号与层号的能力） | `d3d12_shader_dxil_test` 的 `case_gfx_viewport_caps` | `gfx_gs_viewport` 的 SPIR-V 含 `MultiViewport`、不含 `ShaderViewportIndexLayerEXT`；`gfx_vs_viewport` 含 `MultiViewport` 与 `ShaderViewportIndexLayerEXT`、`gfx_vs_layer` 含 `Geometry` 与 `ShaderViewportIndexLayerEXT`；像素段读视口号含 `MultiViewport`、读层号含 `Geometry` |
| `D12-GTS-GEOM`（编译与链接） | `d3d12_gfx_shader_compile_test` 的 `case_geometry_stage`、`case_geometry_without_feature` | 顶点、几何、片元三段一起编并链接，三个对象都非空；摘要记有片元段、片元二进制非空、顶点段因链到几何段而编了软件变体、顶点段不写点大小；空几何段的两段路径由同一可执行文件的 `case_vertex_fragment` 覆盖，只有顶点的一段路径由 `case_vertex_only` 覆盖；报告里没有 `geometryShader` 的设备上入口在译成 NIR 之前拒绝，返回 `VK_ERROR_FEATURE_NOT_PRESENT` |
| `D12-GTS-GEOM`（阶段链接） | `d3d12_shader_link_test` 的 `case_geometry_stage` | 顶点→几何、几何→像素两段对位；几何键阶段为 2、输入与输出各 3 项；`linked_geometry_inputs` 与 `unwritten_geometry_inputs`；几何输出少一项时写一行；空几何段与旧的两段函数结果相同；计算程序当几何段时按种类拒绝 |
| `D12-GTS-GEOM`（管线状态） | `d3d12_pipeline_gfx_test` 的 `case_geometry` | 管线状态收几何句柄：建成行写 `gs=<散列>`、摘要记几何程序版本、几何键的输入输出条数与两段计数、几何句柄可查询；图形能力不报 `geometryShader` 时返回 `E_NOTIMPL` 并写原因；销毁时三段一起交回；没有几何段时建成行写 `gs=none`，后端不收几何段 |
| `D12-GTS-GEOM`（绘制绑定） | `d3d12_cmd_draw_test` 的 `case_draw_bind_geometry` | 绘制前把管线状态的几何句柄交给 `cmd_bind_gfx_shaders`；没有几何段时交空 |
| `D12-GTS-GEOM`（带邻接的拓扑） | `d3d12_draw_rules_test` 的 `case_topology`、`case_strip_cut` | 拓扑 10～13 各成一类，换 Vulkan 的 `LINE_LIST_WITH_ADJACENCY`（6）、`LINE_STRIP_WITH_ADJACENCY`（7）、`TRIANGLE_LIST_WITH_ADJACENCY`（8）、`TRIANGLE_STRIP_WITH_ADJACENCY`（9）；10、11 配 `LINE`，12、13 配 `TRIANGLE`，都不配 `PATCH`；紧挨的 9 与 14 仍是表外、换不出；带邻接的两种带可开图元重启、两种列表不开 |
| `D12-GTS-GEOM`（补丁输入的翻译） | `d3d12_shader_dxil_test` 的 `case_gfx_geometry`、`d3d12_shader_dxbc_test` 的 `case_gfx_geometry_patch` | DXIL 语料 `gfx_gs_patch3` 与 DXBC 语料 `gs_5_0_patch3`（`InputPatch<VSOut, 3>`）译出的 SPIR-V 没有输入图元执行模式、`geometry_patch_vertices` 为 3；其余几何语料为 0 |
| `D12-GTS-GEOM`（补丁输入的编译） | `d3d12_gfx_shader_compile_test` 的 `case_geometry_patch_input` | 补丁列表加控制点数 3 时顶点、补丁输入几何、片元三段编成并链接；补丁输入不给控制点数、补丁输入配三角形列表、三角形输入给控制点数三种在进编译器之前回 `VK_ERROR_INITIALIZATION_FAILED` |
| `D12-GTS-GEOM`（补丁输入的管线状态） | `d3d12_pipeline_gfx_test` 的 `case_untessellated_patch`；`d3d12_tess_rules_test` 的 `test_check_untessellated_patch` | 补片类型加 `gs_5_0_patch3` 建成，编译收拓扑类型 4 与控制点数 3、摘要记 3；补片类型配三角形输入的几何段、三角形类型配补丁输入的几何段在翻译之后回 `E_INVALIDARG`，不调编译；规则头的两个判定各结果码都有用例 |
| `D12-GTS-GEOM`（补丁输入的绘制） | `d3d12_cmd_draw_test` 的 `case_draw_geometry_patch`；`d3d12_draw_rules_test` 的 `case_topology` | 拓扑 35 配补丁输入的几何段：`cmd_set_topology` 收补丁列表、控制点数 3、绘制照录，不写外壳控制点数不符的一行；拓扑 36 跳过并写 `takes a patch of 3 control points, the draw is skipped`，没有后端调用；`d3d12_draw_patch_control_points` 与 `d3d12_draw_patch_fits_geometry` 的边界值（33、35、64、32、65） |
| `VK-GTS-GEOM`（补丁的取顶点） | `panvk_cmd_gs_params_test` 的 `test_patch_list`、`test_topology_and_shapes` | 补丁列表的直接绘制每 `patch_vertices` 个顶点一个图元：7 顶点 3 控制点 2 实例出 2×2 个图元，64 顶点 32 控制点出 2 个，不足一个补丁与控制点数 0 都出 0 个；输入拓扑仍记补丁 |
| `D12-GTS-GEOM`（带邻接的绘制） | `d3d12_cmd_draw_test` 的拒绝用例 | 拓扑 12、13 配三角形管线状态正常录绘制，`cmd_set_topology` 收到 8 与 9；拓扑 10 配三角形管线状态按类型不符跳过（原因写 `topology 10 is a line topology`）；图形能力报 `geometryShader` 为假时拓扑 12 写 `topology 12 has adjacency … geometryShader=FALSE` 并跳过，没有后端调用 |

运行方式与 D3D12 档的全部单测相同：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>
```

通过条件：`d3d12` 套件的条数不减，上述用例为 `OK`，末行 `PASS (0 checks failed)`；驱动 DLL 的 ARM64 构建退出码 0、只导出 `OpenAdapter12`。

输入取自真实程序：几何着色器语料是 dxc 编出的 `gfx_gs_passthrough`（原样输出 3 个顶点）、`gfx_gs_point_quad`（点扩四边形 4 个顶点、输出三角形带）、`gfx_gs_viewport`（写 `SV_ViewportArrayIndex`）与 `gfx_gs_patch3`（3 控制点补丁输入），另有两份 fxc 编出的 DXBC 程序 `gs_5_0` 与 `gs_5_0_patch3`；签名条目按 dxc 与 fxc 的签名表构造。开发板实测的内部图形管线没有几何段，因此几何段的输入按 SDK 头与语料构造，上板后按第 1 条按原样补进用例。

## 上板核对

`-gts` 组与其中的 `gts_gs`、`gts_vp`、`gts_vp_vs`、`gts_clip`、`gts_adj`、`gts_patch_gs`、`gts_patch_gs_tri` 七个子测试由探针 `d12a-probe` 提供。限制：探针的当前版本不含这一组时，先按第 2、3 条核对。`-draw` 组与末行格式 `RESULT pass=<n> fail=<n> exit=<n>` 由现有探针提供。

1. `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -gts`：`gts_gs`（几何着色器把点扩成四边形，读回覆盖范围）、`gts_vp`（几何着色器写视口号，两个视口各画一半）、`gts_vp_vs`（顶点段直接写视口号、没有几何段，两个视口各画一半）、`gts_clip`（裁剪距离切掉一半三角形）四行 `PASS`，末行 fail 为 0。无可见画面（离屏，读回比对）。`gts_vp_vs` 在设备的 1006 不报视口号一位时打 SKIP 并写 `reason=vp_rt_index_cap`，不计入；报真而建不成管线状态时判失败。
   `gts_adj`（四种带邻接的拓扑各一个图元，两种情形）一行 `PASS`：没有几何段时只画真顶点（线段的中段与三角形内侧为图元色，邻接顶点处为清除色），带 `lineadj` 与 `triangleadj` 输入的几何段读邻接顶点取色（红、黄、绿、青）。驱动日志没有 `has adjacency` 与 `outside the primitive topology table` 的跳过行。本驱动上带几何段的管线状态建不成时打 `SKIP reason=gs_pso`，原因末尾写 `case=plain:PASS`（没有几何段一种已经通过）。无可见画面（离屏，读回比对）。
   `gts_patch_gs`（3 控制点补丁送几何段，7 个顶点、两个整补丁，几何段的输出经流输出取回）一行 `PASS`：填充大小 144、6 个顶点的位置与颜色逐字相同；本驱动已实现这种输入，管线状态建不成时判 `FAIL reason=patch_gs_pso`，不打 SKIP。不符时另打 7 行 `stage=dump`，列出读回的全部 42 个双字。对照项 `gts_patch_gs_tri`（同一几何段逻辑改三角形输入 `gts_patch_tri_gs`、同样 7 个顶点按三角形列表画、同样的流输出与期望值）一行 `PASS`；两项一过一不过时，错误只在补丁输入一侧。驱动日志没有 `the draw is skipped` 的跳过行；PanVK 的标准错误没有 `an untessellated patch-list input` 与 `differs from the input patch size` 两行。无可见画面（不光栅化）。
2. 探针输出（PanVK 把内部设备的建成行写到标准错误，不进驱动日志）：每个适配器一行 `internal logical device ready`，启用特性一段有 `geometryShader=1`、`multiViewport=1`、`shaderOutputViewportIndex=1`、`shaderOutputLayer=1`。驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`：带几何段的管线状态，`pfnCreatePipelineState` 的建成行带 `gs=` 一段且不是 `none`。
3. 回归（启用 `multiViewport` 改变了所有顶点与片元着色器的编译）：`$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -draw` 末行 fail 与本包之前的驱动包相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1134 | `-gts`：`gts_gs`、`gts_clip` 两个适配器都 `PASS`；`gts_vp` 两个适配器都 `SKIP reason=gs_pso hr=0x887a0005 removed=0x887a0020`，末行 `RESULT pass=4 fail=0 exit=0`。`gts_vp` 的几何着色器写 `SV_ViewportArrayIndex`，建管线状态时驱动以"内部设备没有启用 multiViewport 与 shaderOutputViewportIndex"拒绝（`E_NOTIMPL`），运行时随即把设备置为移除；而同一进程探针输出里内部设备的启用特性四项都是 1，建管线一侧的判定读到的能力与实际启用的不符，待核对。带几何段的建成行 2 行带 `gs=<散列>`，第一次建时写一行"不进着色器缓存与管线库"。`-draw` 38/0，与上一包相同（两个线框绘制也通过）。 |
| 2026-11-18 | 电脑，WARP（`-gts -warp`） | `gts_gs`、`gts_vp`、`gts_clip` 三个子测试 `PASS`；`gts_vp_vs` 记 `SKIP reason=vp_rt_index_warp hr=0x80070057 removed=0x00000000`——软件适配器（WARP）的 `D3D12_FEATURE_D3D12_OPTIONS` 报 `vp_rt_index=1`，却建不成顶点段写视口号的管线状态（运行时返回 `E_INVALIDARG`，它把 DXIL 转成 SM 5.x 的 DXBC，非几何段带不了视口号），失败在运行时而不在驱动，跳过不判。末行 `RESULT pass=3 fail=0 exit=0`；`-gsh -warp` 12/0、`-draw -warp` 20/0，与改动前相同。 |
| 2026-11-18 | 30.0.1118.1717 | `RK_D3D12_LEVEL=11_0` 的 `-gts`：`gts_gs`、`gts_vp`、`gts_clip` 两个适配器都 `PASS`，带几何段的管线状态都建成，驱动日志没有 `rejected: graphics shader`，没有 `removed=0x887a0020`。`gts_vp_vs` 的结果见视口与裁剪模块的 `testing.md`。`-draw` 38/0、`-gsh` 24/0，`-gsh` 各项结论与 30.0.1118.1134 相同。 |
| 2026-11-18 | 电脑，WARP、NVIDIA GeForce RTX 4070 SUPER（三个 LUID）、Intel UHD Graphics 770 | `gts_vp_vs` 的像素段输入与顶点段输出对齐（两段的 `SV_ViewportArrayIndex` 都在寄存器 1）、两个三角形各自盖住整张 NDC 之后：`-gts -warp` 四项 `PASS`，末行 `RESULT pass=4 fail=0 exit=0`；`-gts`（四个硬件适配器）每个适配器四项 `PASS`，末行 `RESULT pass=16 fail=0 exit=0`。`gts_gs`、`gts_vp`、`gts_clip` 的结果与改动前相同。 |
| 2026-11-25 | 电脑，WARP（`-gts -warp`） | 加 `gts_adj` 之后：`gts_adj` `PASS`（没有几何段一种判 3700 个像素、带几何段一种判 3788 个像素，都 0 不符）；其余各项与改动前相同，末行 `RESULT pass=23 fail=0 exit=0`。开发板上尚未运行。 |
| 2026-11-25 | 电脑，WARP、NVIDIA GeForce RTX 4070 SUPER（三个 LUID）、Intel UHD Graphics 770 | 加 `gts_patch_gs`、`gts_patch_so` 之后：`-gts -warp` 两项 `PASS`（各判 36 个双字、0 不符、填充 144），末行 `RESULT pass=25 fail=0 exit=0`（`gts_tess_lines`、`gts_tess_spacing` 照旧 `SKIP reason=warp_isoline`）。`-gts`：三个 NVIDIA 适配器两项都 `PASS`；Intel UHD Graphics 770 的 `gts_patch_so` `PASS`、`gts_patch_gs` `FAIL`（填充 144 而 36 个双字里 27 个不符，第 0 个双字读到 0，期望 0x3e000000），WARP 与 NVIDIA 的结果相同，判为该适配器的问题。补丁拓扑配几何段而打开光栅化的管线状态 WARP 上运行时回 `E_INVALIDARG`（调试层原文见 design.md），探针因此改为经流输出核对几何段的输出。开发板上尚未运行。 |
| 2026-11-25 | 电脑，WARP、NVIDIA GeForce RTX 4070 SUPER（三个 LUID）、Intel UHD Graphics 770 | 加对照项 `gts_patch_gs_tri`（同一几何段逻辑改三角形输入）与失败时的全量双字打印之后：`-gts -warp` 末行 `RESULT pass=27 fail=0 exit=0`，`gts_patch_gs`、`gts_patch_gs_tri` 都 `PASS`。`-gts`：三个 NVIDIA 适配器两项都 `PASS`；Intel UHD Graphics 770 两项都 `FAIL`，42 个双字逐字相同（每个顶点的第 0、1 个双字是 `0x00000000 0x000000cd`，期望在第 0、1 个双字的位置 xy 出现在第 2、3 个双字），补丁输入与三角形输入的错法一样，该适配器的问题与补丁输入无关，出在几何段输出 `SV_Position` 的流输出上（`gts_patch_so` 不经几何段，`PASS`）。末行 `RESULT pass=112 fail=4 exit=1`，另两项 `FAIL` 是该适配器原有的 `gts_tess_lines`、`gts_tess_spacing`。开发板上尚未运行。 |

| 2026-11-29 | 30.0.1129.20 | 通过（两个架构）：`-gts` `RESULT` 60/0，`gts_patch_indirect`、`gts_patch_so_full` 各 2 行 PASS（间接绘制配未细分的补丁、补丁直送流输出按补丁计数） |