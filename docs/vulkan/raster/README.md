---
id: VK-RAST
title: 光栅化补齐
paths:
  - mesa:src/panfrost/vulkan/tests/panvk_viewport_array_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_clip_cull_test.c
  - mesa:src/panfrost/vulkan/panvk_viewport_array.c
  - mesa:src/panfrost/vulkan/panvk_clip_cull.c
  - mesa:src/panfrost/vulkan/panvk_polygon_mode_gs.c
  - mesa:src/asahi/compiler/agx_nir_lower_cull_distance.c
  - mesa:src/panfrost/compiler/pan_nir_lower_noperspective.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_poly.c
---
# 光栅化补齐

上级：[Vulkan 驱动](../README.md)。

Mali 的硬件没有视口结构、裁剪平面、填充模式与自定义采样位置。本模块把这四项补在驱动里，另补上分层的间接绘制。五项各有小模块，共用一套 varying 固定槽与一组图形 sysval 开关。

一次绘制分两处决定行为。建管线时按设备能力决定哪段代码编进着色器；绘制时按动态状态决定这段代码这次走不走。两处必须分开：PanVK 报 `VK_EXT_graphics_pipeline_library`，片元着色器可能与顶点阶段分开编，编译时不知道绘制会绑什么（`panvk_vX_physical_device.c`、`panvk_vX_shader.c`）。

## 一次绘制里的顺序

### 编译期

1. 建设备时打开的能力位决定 varying 固定槽掩码，见本文"varying 固定槽"一节。
2. 预光栅化阶段：先撤销 Vulkan runtime 对 clip/cull 的合并位置，分别换成独立 vec4 槽；VS/GS 按原样写剔除距离的原值，另把插值量写进两个单独的槽（`panvk_clip_cull.c` 的 `panvk_nir_lower_clip_cull_distance_to_vec4s`、`panvk_nir_lower_vs_cull_distances`）。几何着色器在 poly 拆段前把输出的槽偏移展开并折成常量（`panvk_nir_lower_gs.c` 的 `panvk_nir_lower_gs_io`）。
3. 顶点、域与几何阶段：没写视口号的着色器补"输出视口号 = 0"（几何着色器每个发射的顶点各一条；`panvk_viewport_array.c` 的 `panvk_nir_init_viewport_index`）。
4. 片元阶段：按能力位插四段代码，分三处排在 `nir_assign_io_var_locations` 之前（`panvk_vX_shader.c`）。
5. 几何阶段：填充模式是 LINE 或 POINT 时生成内部几何着色器，按键缓存，第一次遇到才编（`panvk_polygon_mode_gs.c`）。

### 绘制期

1. 选内部几何着色器：多边形模式先选，直通几何着色器随后，两者共用一个绑定槽（`csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_polygon_mode`、`cmd_gs_bind_passthrough`）。
2. 填图形 sysval：视口数组、逐视口裁剪框、两个距离个数、剔除状态与朝向开关，见本文"图形 sysval 开关"一节。
3. 写硬件状态：`SCISSOR_BOX` 与深度夹取写所有活动视口的并集，varying 属性描述符按同一个掩码排（`csf/panvk_vX_cmd_draw.c` 的 `prepare_vp`）。
4. 渲染通道第一次绘制：建帧缓冲描述符，把采样位置表的地址指过去（`csf/panvk_vX_cmd_draw.c` 的 `get_fb_descs`）。
5. 间接绘制且层数大于 8：按 tiler 描述符循环发硬件顶点作业（`csf/panvk_vX_cmd_draw.c` 的 `emit_idvs`）。
6. 顶点着色器编出空二进制（什么也不写）时：没有应用几何着色器就整个跳过这次绘制；绑了应用几何着色器仍然画，图元由几何着色器生成（`panvk_cmd_gs_params.h` 的 `panvk_draw_skip_without_vs`）。

### 小模块之间的先后

- 多边形模式几何着色器搬裁剪与剔除距离的四个槽，因此依赖距离的槽形（`panvk_polygon_mode_gs.c` 的 `move_outputs`）。
- 视口号的槽号由掩码里排在它前面的位数定，开距离能力后往后挪。顶点端与片元端必须用同一个掩码。
- 层号与视口号的输出共用视口号这个 varying，不能分开处理。
- 采样位置与其余四项没有数据往来，只换帧缓冲描述符里的一个地址。

## 片元着色器里加的代码

四条规则：

- 编不编只看设备能力位，不看顶点阶段写了什么。
- 运行时由图形 sysval 的一个值控制，不内联成常数。
- 四段代码分三处插入，都排在 `nir_assign_io_var_locations` 之前：新加的输入要分到驱动位置。
- 能力没打开时一条指令不加，二进制与本模块改动之前逐字节相同，单测按冻结的基线路径核对（`panvk_viewport_array_test.c`、`panvk_clip_cull_test.c`）。

| 加的代码 | 编进条件 | 运行时开关 | 开关关闭时 | 代码 |
|---|---|---|---|---|
| 按视口号判裁剪框 | `multiViewport` | `fs_viewport_scissor.count` | 整段跳过，不丢弃任何片元 | `panvk_viewport_array.c` 的 `panvk_nir_lower_fs_viewport_scissor` |
| 裁剪距离逐个判小于 0 | `shaderClipDistance` | `fs_clip_cull.clip_count` | 整段跳过 | `panvk_clip_cull.c` 的 `panvk_nir_lower_fs_clip_distances` |
| 剔除距离判"插值量在像素内三个点上都为 0" | `shaderCullDistance` | `fs_clip_cull.cull_count` | 整段跳过 | 同上 |
| `gl_FrontFacing` 改读朝向槽 | `fillModeNonSolid`，且程序用了 `gl_FrontFacing` | `fs_polygon_mode.facing` | 取硬件 `PRIMITIVE_FLAGS` 里的朝向 | `panvk_polygon_mode_gs.c` 的 `panvk_nir_lower_fs_polygon_facing` |

### 按视口号判裁剪框

硬件裁剪框是所有活动视口的并集。图元落在别的视口的框里时，硬件不裁它。

片元着色器读平面插值的视口号，按号从逐视口裁剪框数组取四个整数，像素落在闭区间外就丢弃，并置 `uses_discard`。

- 视口号不小于活动视口个数时按 0 号取，与顶点阶段的取法相同。
- 个数为 0 时整段跳过。视口只有一个的绘制因此不判。
- 读的是片元自己的像素坐标（整数，原点左上），不是加了半个像素的插值坐标。

### 裁剪距离逐个判小于 0

顶点阶段仍然写 `CLIP_DIST0` 与 `CLIP_DIST1`。片元着色器新建两个按位置插值的 vec4 输入，把 8 个距离逐个判小于 0，成立就丢弃。

每个距离另配一道"距离序号小于个数"的门槛。个数以外的槽里是缓冲里的旧值，顶点阶段没写，拿去判会丢掉不该丢的片元。

### 剔除距离判插值量

规范要求"所有顶点的剔除距离都为负才丢掉整个图元"，硬件没有这个判断。顶点阶段仍然把剔除距离写进 `CULL_DIST0/1`，另把每个剔除距离的插值量"距离 ≥ 0 ? 1 : 0"写进两个单独的槽；片元阶段在像素中心、中心右移 7/16 像素、中心下移 7/16 像素三个点上读插值量，三处都为 0 就丢弃。

插值量在屏幕上是仿射函数，三个不共线的点上都为 0 等价于"图元内处处为 0"。顶点一侧照 Asahi 的 `src/asahi/compiler/agx_nir_lower_cull_distance.c`（MIT 许可，只读参考），插值量的槽也与它相同（`VARYING_SLOT_CULL_PRIMITIVE`）。片元一侧不照它用屏幕空间导数：导数会让每个应用片元着色器都带辅助线程，见[裁剪与剔除距离的设计](clip-cull/design.md)的"剔除判断不用导数"。插值量按线性（不透视）插值。原值留在 `CULL_DIST0/1`，片元着色器读 `gl_CullDistance`、几何着色器读 `gl_in[].gl_CullDistance` 得到的都是应用写的值。

### 朝向

线与点上硬件给出的朝向没有意义。绑了多边形模式几何着色器时，`gl_FrontFacing` 改读内部几何着色器写的朝向槽；没绑时仍取硬件值。程序不用 `gl_FrontFacing` 时这一段不加指令。

### 注入之后的 noperspective 读取

Mali 只有平面与透视校正两种插值。noperspective 输入由顶点端把值乘裁剪坐标的 w、片元端再乘片元坐标的 w 还原成线性插值（`pan_nir_lower_noperspective.c`）。顶点端按片元着色器读了哪些 noperspective 槽来乘；片元端只在入口块里找这类读取，找到才处理，找不到整段不改。

前三段注入插在片元着色器开头，都带分支，应用自己的读取于是落在后面的块里。只靠后端时，顶点端照乘、片元端一条都不乘，插出来的值差一个 w 的比例：CTS `dEQP-VK.draw.*.linear_interpolation`（`interpolateAtOffset` 与 `interpolateAtSample` 读 noperspective 输入）最大差约 0.47（开发板实测，`renderpass` 与 `dynamic_rendering` 两组共 5 条）。

现在编译前的后处理（`panvk_nir_lower_poly.c` 的 `panvk_nir_postprocess`）先运行 `panvk_nir_lower_fs_noperspective`：

- 入口块里没有、别的块里有 noperspective 读取时，照后端的写法逐个乘片元坐标的 w（w 用同一个重心坐标取）。
- 入口块里有时整段交给后端，两边不会都乘。
- 只改 `VARYING_SLOT_VAR0` 起的应用槽，与顶点端乘 w 的范围相同；剔除插值量（槽 28、29）两端都不乘。

离线单测 `panvk_godot_spv` 的 `test_cts_linear_interpolation` 用 CTS `offset_min_1_sample` 的片元着色器核对，见[线框与点填充的测试](fill-mode/testing.md)。

## varying 固定槽

编译器排 varying 缓冲时，特殊槽在前、一般槽在后，每个槽 16 字节（`bifrost_compile.c` 的 `bi_varying_base_bytes`）。偏移按掩码 `pan_compile_inputs.fixed_varying_mask` 算（`pan_compiler.h`）：

- 特殊槽：16 × 掩码里槽号比它小的位数。
- 一般槽：16 × (掩码总位数 + 槽号 − 32)。

掩码为 0 时，特殊槽与 `VARYING_SLOT_VAR0` 都落到偏移 0。顶点端写的视口号或距离会盖住应用的第一个 varying。每项能力因此各占掩码一位：

| 能力 | 进掩码的槽 | 槽号 |
|---|---|---|
| `multiViewport` | 视口号 | 23 |
| `shaderClipDistance` | `CLIP_DIST0`、`CLIP_DIST1` | 17、18 |
| `shaderCullDistance` | `CULL_DIST0`、`CULL_DIST1`；剔除插值量 `VARYING_SLOT_CULL_PRIMITIVE` 与下一槽 | 19、20；28、29 |
| `fillModeNonSolid` | 朝向 `VARYING_SLOT_FACE` | 24 |

驱动两处按同一算式镜像：编译着色器时填掩码、绘制时排 varying 属性描述符（`panvk_vX_shader.c`、`csf/panvk_vX_cmd_draw.c`）。Bifrost 链接时也按这个算式占位，但只给视口号占位，其余特殊 varying 照旧排一般槽（`panvk_vX_shader.c` 的 `panvk_vX_shader_link`）。

### 只开一组能力

| 打开的能力 | 该组的缓冲内偏移 | `VARYING_SLOT_VAR0` 起 |
|---|---|---|
| 只有 `multiViewport` | 视口号 0～15 | 16 |
| 只有 `shaderClipDistance` | `CLIP_DIST0` 0～15、`CLIP_DIST1` 16～31 | 32 |
| 只有 `shaderCullDistance` | `CULL_DIST0` 0～15、`CULL_DIST1` 16～31、插值量 32～63 | 64 |
| 只有 `fillModeNonSolid` | 朝向 0～15 | 16 |

### 四组都开

| varying | 槽号 | 缓冲内偏移 |
|---|---|---|
| `CLIP_DIST0` | 17 | 0～15 |
| `CLIP_DIST1` | 18 | 16～31 |
| `CULL_DIST0` | 19 | 32～47 |
| `CULL_DIST1` | 20 | 48～63 |
| 视口号 | 23 | 64～79 |
| 朝向 | 24 | 80～95 |
| 剔除插值量 0～3 | 28 | 96～111 |
| 剔除插值量 4～7 | 29 | 112～127 |
| `VARYING_SLOT_VAR0` 起的一般 varying | 32 起 | 128 起 |

视口号的槽号随能力组合变：只开多视口时是槽 0；再开一组距离能力时是槽 2（偏移 32）；两组距离都开时是槽 4（偏移 64）。朝向总排在四个距离槽与视口号之后；两个插值量槽的槽号最大，排在最后，开不开剔除不影响视口号与朝向的位置。

`VARY_SIZE` 的总槽数由 `panvk_varying_slot_count()` 计算：固定槽数加 VS/FS 一般 varying 数量的较大值。v10 的 `output_count/input_count` 不含固定槽，不能再按这两个数量扫描 varying 表的前几项；例如 6 个固定槽加 1 个一般颜色必须是 7 槽，四组全开时固定槽是 8 个（`panvk_viewport_array.h`、`csf/panvk_vX_cmd_draw.c`）。

片元着色器用 `LD_VAR_BUF_IMM` 读 varying 时，立即数是 8 位字节偏移（`ISA.xml`），只寻得到缓冲的前 16 个槽。驱动按"输入个数不超过 16"选这条指令（`panvk_vX_shader.c`），偏移却按位置算（固定槽在前，一般 varying 按 VAR 号排）。四组全开时 `VARYING_SLOT_VAR8` 起的偏移就超过 255，打包时会写坏相邻字段（`va_pack.c`），见下面"各小模块的限制"。

一项能力都不打开时掩码是 0，各槽号与改动前相同，`VARYING_SLOT_VAR0` 仍在偏移 0。驱动既不写也不读这些槽。

## 图形 sysval 开关

| 字段 | 位宽 | 谁填 | 0 或没写时的含义 |
|---|---|---|---|
| `viewport_array.addr` | 64 | 绘制准备，这次绘制要用视口数组时写；判定是纯函数 `panvk_viewport_array_needed`，几何着色器四个变体逐段参与 | 没写地址：顶点变体与几何各段都没有读者；要读而分配失败时绘制报错，不按地址 0 画 |
| `viewport_array.count` | 32 | 绘制准备，写活动视口个数；这段只在视口状态变脏或换绑顶点着色器时执行 | 0：视口号一律按 0 号取 |
| `fs_viewport_scissor.addr` | 64 | 绘制准备，绑的片元着色器读它时写 | 没写地址 |
| `fs_viewport_scissor.count` | 32 | 绘制准备，与 `addr` 同一次写 | 0：片元着色器不判逐视口框 |
| `fs_clip_cull.clip_count` | 32 | 绘制准备，取最后预光栅化阶段的裁剪距离个数 | 0：不判裁剪距离 |
| `fs_clip_cull.cull_count` | 32 | 绘制准备，与 `clip_count` 同一次写 | 0：不判剔除距离 |
| `polygon_mode.cull_mode` | 32 | 只在绑了多边形模式几何着色器的绘制上写 | 没写：没有着色器读它 |
| `polygon_mode.front_ccw` | 32 | 与 `cull_mode` 同一次写，按动态状态 | 0：正面方向取顺时针 |
| `polygon_mode_restart.swapped_flags` | 32 | 与 `cull_mode` 同一次写：线框画图元重启打开的索引三角形带时取 1，否则取 0（`panvk_polygon_mode_swapped_flags`） | 0：多边形模式几何着色器不读展开内核存的对调标志 |
| `fs_polygon_mode.facing` | 32 | 每次绘制都算：绑了取 1、没绑取 0 | 0：`gl_FrontFacing` 取硬件朝向 |

`set_gfx_sysval` 先比旧值，不同才写并置脏位。没有着色器读某个字段时，驱动不写它，也不多出推常量（`panvk_cmd_draw.h`）。

## 应用故障的诊断接口

以下三项不是新的光栅化算法，而是本包打开能力后为应用回归加的诊断与防护：

- **着色器编译**：`MESA_SPIRV_DUMP_PATH` 打开时，每次编译打印 stage、name 与 `source_blake3`，对应 dump 文件名，用于定位 Godot 首次编着色器断言；字段与限制见[着色器输出层号与视口号](layer-viewport-output/README.md)的"SPIR-V 编译诊断"。
- **描述符池**：容量计算使用 64 位中间值并拒绝溢出，正常池的公式没有放大；`OUT_OF_POOL_MEMORY` 分成"无空闲集"与"堆空间不足"两条日志，写出 pool、`maxSets`、空闲集号、`free_size`、本次 `descs_size`、布局数量与 variable count（`panvk_descriptor_calc.h`、`panvk_vX_descriptor_set.c`）。
- **资源表地址 0**：used NULL 集、非空集地址 0 与尺寸溢出都会使命令缓冲进入错误并写日志；合法空集写成 `address=0,size=0,contains_descriptors=false`，不再标成可读描述符表（`panvk_descriptor_calc.h`、`panvk_vX_cmd_desc_state.c`）。分配失败时原有的批量回滚与输出句柄置空保持不变。

`panvk_descriptor_calc` 单测覆盖 52 组描述符类型/数量、64 位容量边界、NULL/空集/非空集及地址 0（`panvk_descriptor_calc_test.c`）。这些改动提供失败原因并挡住无效 GPU 地址；Blender 是否还需要改正常池容量，必须看新日志里的实际字段，不能仅凭静态代码认定。

## 能力与开关

建设备时打开这些能力，判据是 `panvk_has_geometry_shaders()`：架构是 v10，且环境变量 `RK_VK_GS` 不是 `0`（`panvk_vX_physical_device.c`）。下表里"打开"指这一条成立。

| 能力或限值 | 打开时 | 未打开时 |
|---|---|---|
| `VkPhysicalDeviceFeatures.multiViewport` | 真 | 假 |
| `VkPhysicalDeviceLimits.maxViewports` | 16 | 1 |
| `VkPhysicalDeviceLimits.viewportSubPixelBits` | 8 | 0 |
| `VkPhysicalDeviceFeatures.shaderClipDistance` | 真 | 假 |
| `VkPhysicalDeviceFeatures.shaderCullDistance` | 真 | 假 |
| `maxClipDistances`、`maxCullDistances` | 各 8 | 各 0 |
| `maxCombinedClipAndCullDistances` | 8 | 0 |
| `VkPhysicalDeviceFeatures.fillModeNonSolid` | 真 | 假 |
| `VkPhysicalDeviceVulkan12Features.shaderOutputLayer` | 真 | 假 |
| `VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex` | 真 | 假 |
| `VkPhysicalDeviceFeatures.vertexPipelineStoresAndAtomics` | 真 | 假 |
| `VK_EXT_sample_locations` | 报，另需 `RK_VK_SAMPLE_LOCATIONS=1` | 不报 |

- `viewportBoundsRange` 不随能力变，前后都是 `{INT16_MIN, INT16_MAX}`：`maxViewportDimensions` 是 16384，这个范围已经盖住规范要求的取值区间。
- 合计 8 是编译侧的形状前提：裁剪加剔除一共 8 个距离，恰好装进四个 vec4 槽。
- `vertexPipelineStoresAndAtomics` 在 v13 及以上仍按 driconf 的 `pan_enable_vertex_pipeline_stores_atomics` 报。调试开关 `pan_force_enable_shader_atomics` 可以在任何架构上强制报。
- `VK_EXT_sample_locations` 还要第二个开关，见下表。

两个环境变量：

| 变量 | 取值 | 缺省 | 作用 |
|---|---|---|---|
| `RK_VK_GS` | `0` 关闭，其余取值（含不设）打开 | 打开 | 几何着色器与本模块各项能力的总开关，建设备时读一次并写一行日志 |
| `RK_VK_SAMPLE_LOCATIONS` | `1` 打开，其余取值（含不设）关闭 | 关闭 | 采样位置的总开关，与 `RK_VK_GS` 同时满足才报扩展 |

- `RK_VK_GS` 只对 v10 起作用：v9 及以前、v12 及以后都报假与 1，不受这个变量影响。
- `RK_VK_SAMPLE_LOCATIONS` 在第一次查扩展时读一次，进程内复用，写一行日志（`panvk_sample_locations.c` 的 `panvk_sample_locations_env_init`）。

## 各小模块的限制

每条一句话，详细做法与理由见各行所链模块的"限制"一节。

| 限制 | 结论 | 在哪 |
|---|---|---|
| 各视口深度范围不同又开深度夹取 | 图元按所有视口的并集夹，深度可以超出所属视口的范围 | [多视口与裁剪数组](viewports/README.md) |
| 视口数组或逐视口裁剪框分配失败 | 只按硬件并集画，图元会落到别的视口的框里；每种失败限次写一行日志 | [多视口与裁剪数组](viewports/README.md) |
| 裁剪框坐标超范围 | 写进数组与寄存器前夹到 `[0, 65535]`，超出的像素不再被丢弃 | [多视口与裁剪数组](viewports/README.md) |
| 只有 v10 打开这一档 | v9 及以前、v12 及以后报 `multiViewport` 假、`maxViewports` 1 | [多视口与裁剪数组](viewports/README.md) |
| 一个图元的视口号 | 按平面插值取顶点值，同一图元的各片元取到同一个号 | [多视口与裁剪数组](viewports/README.md) |
| 几何阶段写视口号 | 这个槽的排法未在开发板上核对 | [多视口与裁剪数组](viewports/README.md) |
| 裁剪与剔除的判据未上板 | 判"插值后的距离小于 0"与"插值量在像素内三个点上都为 0"，开发板上按 CTS 判 | [裁剪与剔除距离](clip-cull/README.md) |
| 应用几何着色器当距离的生产者 | poly 拆段前已换成独立 vec4 输入/输出、输出偏移折成常量并另写剔除插值量；NIR 与二进制单测已覆盖，实际 CTS 与图像仍未在开发板核对 | [裁剪与剔除距离](clip-cull/README.md) |
| 片元读 varying 的 8 位偏移 | 固定槽占满时 `VARYING_SLOT_VAR8` 起超出 `LD_VAR_BUF_IMM` 的寻址范围，驱动未挡；四组全开时一般 varying 不超过 8 个才安全 | [裁剪与剔除距离](clip-cull/README.md) |
| 直通几何着色器搬距离槽 | `num_slots` 用距离个数而非槽数；未在开发板核对 | [裁剪与剔除距离](clip-cull/README.md) |
| 细分当距离的生产者 | 架构 10 上报 `tessellationShader`；域着色器当距离的生产者时，距离槽形、剔除插值量与软件变体见[细分模拟的设计](../gs-tess-so/tessellation/design.md#裁剪与剔除距离) | [裁剪与剔除距离](clip-cull/README.md) |
| 线框与带流输出或写多条顶点流的应用几何着色器同用 | 应用几何着色器的多边形模式变体只为不带流输出、只写 0 号流的几何着色器编，其余按填充画并限次写一行日志 | [线框与点填充](fill-mode/README.md) |
| 线框与流输出、邻接拓扑、多视图渲染通道同用 | 同样按填充画并写日志：会丢掉捕获内容、顶点数对不上、多视图降低未核对 | [线框与点填充](fill-mode/README.md) |
| 线框的深度偏移 | 深度偏移在线与点上的行为未查到，上板看 CTS 结果 | [线框与点填充](fill-mode/README.md) |
| 跨近平面的三角形 | 线框只画硬件的裁剪边，近平面上新产生的切割边不画 | [线框与点填充](fill-mode/README.md) |
| 打开 `fillModeNonSolid` 的设备 | 每个顶点着色器多编一个软件变体，不用于绘制时只是编译期多一份 | [线框与点填充](fill-mode/README.md) |
| 多视图与写层号 | 互斥：多视图渲染通道的 `layerCount` 必须是 1 | [着色器输出层号与视口号](layer-viewport-output/README.md) |
| 层数大于 1 而着色器没写层号 | 命令流按描述符循环发，其余描述符对 0 层图元怎么处理未核对 | [着色器输出层号与视口号](layer-viewport-output/README.md) |
| 层号越界、层数大于 8 | 越界行为未核对；按描述符循环的分支没有用例覆盖 | [着色器输出层号与视口号](layer-viewport-output/README.md) |
| 硬件是否按采样位置表光栅化 | 未确认，扩展因此缺省不报；上板按"覆盖是否随表变化"判 | [采样位置](sample-locations/README.md) |
| 一个渲染通道一张采样位置表 | 子通道之间改表没有实现；网格只支持 1×1 | [采样位置](sample-locations/README.md) |
| 采样位置的采样数 | 只支持 1、4、8、16；v10 没有 2 倍采样的固定模式 | [采样位置](sample-locations/README.md) |
| 采样位置的动态命令 | `vkCmdSetSampleLocationsEXT` 这条路没有用例，用例走管线状态 | [采样位置](sample-locations/README.md) |

顶点着色器写内存还有一条限制：多视图渲染通道里仍走硬件顶点着色器，副作用按视图、按顶点各执行一次。做法见[有副作用的顶点着色器](../gs-tess-so/vs-side-effects/design.md)的"多视图渲染通道"一节。

## 依赖与被依赖

- 依赖编译器排 varying 缓冲：槽偏移的算式在 `bi_varying_base_bytes`。驱动排缓冲的两处按同一算式，Bifrost 链接处只给视口号占位。
- 依赖[几何、细分与流输出](../gs-tess-so/README.md)的直通几何着色器：填充模式复用同一套生成、缓存、绑定与派发链。
- 依赖 Vulkan 运行时的动态状态：视口、裁剪框、填充模式、剔除状态与采样位置都从那里取。
- 被依赖：`vkgeom -raster` 组的 25 项按各模块的做法判，用例与判据见各模块的 `testing.md`。

## 术语

- sysval：着色器从推常量区读的一组运行时值，绘制准备填。本模块用五组：视口数组、逐视口裁剪框、裁剪与剔除个数、剔除状态、朝向开关。
- 直通几何着色器：驱动为"要把顶点阶段运行成计算、再由 rast 画"的绘制生成的内部几何着色器，把每个输入图元原样输出。
- 多边形模式几何着色器：填充模式为 LINE 或 POINT 时生成的内部几何着色器，输入三角形，输出线带或点。
- 固定槽：进 varying 缓冲固定槽掩码的特殊 varying，排在一般 varying 之前，偏移由掩码位序定。

## 下级模块

<!-- docs-tree:begin -->
- [多视口与裁剪数组](viewports/README.md)（`VK-RAST-VPORT`）：16 个视口：视口变换按视口号在着色器里选，各视口的裁剪框在片元着色器里判。
- [裁剪与剔除距离](clip-cull/README.md)（`VK-RAST-CLIP`）：8 个裁剪或剔除距离，在片元着色器里丢弃。
- [线框与点填充](fill-mode/README.md)（`VK-RAST-FILL`）：fillModeNonSolid：内部几何着色器把三角形换成边或点。
- [着色器输出层号与视口号](layer-viewport-output/README.md)（`VK-RAST-LVOUT`）：shaderOutputLayer 与 shaderOutputViewportIndex。
- [采样位置](sample-locations/README.md)（`VK-RAST-SLOC`）：VK_EXT_sample_locations。开发板实测：设开关报出扩展后，4、8、16 倍三档的覆盖不随采样位置表变化（2 倍颜色附件不支持），硬件光栅化不按这张表取点；扩展缺省不报，开关保留供诊断。
- [片元着色速率](fragment-shading-rate/README.md)（`VK-RAST-FSR`）：VK_KHR_fragment_shading_rate：Mali-G610（v10）没有可变速率着色硬件，规范要求的 2×2、2×1 粗粒度着色做不出；按全速率着色冒充不符合规范。
<!-- docs-tree:end -->
