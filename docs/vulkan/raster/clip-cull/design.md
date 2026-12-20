# 裁剪与剔除距离的设计

本文件写两组距离怎样从 Vulkan runtime 的合并形状拆回独立槽、剔除距离的插值量怎样另占槽、几何着色器的输出偏移怎样折成常量、片元阶段的两组判断，以及固定槽与个数 sysval 的排法。

术语与代码位置见 [裁剪与剔除距离](README.md)（`VK-RAST-CLIP`）。以下文件都指 `mesa/src/mesa-26.0.8/src/panfrost/` 下：`vulkan/panvk_clip_cull.c`、`vulkan/panvk_clip_cull.h`、`vulkan/panvk_nir_lower_gs.c`、`vulkan/panvk_passthrough_gs.c`、`vulkan/panvk_vX_shader.c`、`vulkan/panvk_shader.h`、`vulkan/panvk_vX_cmd_draw.c`、`vulkan/csf/panvk_vX_cmd_draw.c`、`compiler/bifrost/bifrost_compile.c`。

## 概述

genxml 里没有任何裁剪平面的字段。编译器的现成降低 `nir_lower_clip_fs` 用不了：它要求 I/O 保持未降低的形态（`src/compiler/nir/nir_lower_clip.c`），而且个数要编译时知道；PanVK 报 `EXT_graphics_pipeline_library`，片元着色器可能与顶点阶段分开编，个数编译时不知道（`panvk_vX_physical_device.c`）。这一步由 PanVK 自己在片元着色器里插。

剔除距离也一样：规范要求"所有顶点的剔除距离都为负才把整个图元丢掉"，硬件没有这个判断。Asahi 的办法是顶点端把每个剔除距离换成插值量"距离 ≥ 0 ? 1 : 0"，片元端"插值量在图元内处处为 0"就等价于"所有顶点都在外侧"；线性插值下这又等价于"某处为 0 且屏幕空间导数为 0"（`src/asahi/compiler/agx_nir_lower_cull_distance.c`）。本驱动的顶点端照这个办法；片元端不用导数，改在像素内三个点上求值，见"剔除判断不用导数"。

五个微模块的分工：

- 两组独立 vec4 槽（`VK-RAST-CLIP-SPLIT`）撤销 runtime 的合并，把裁剪与剔除分开。
- 剔除插值量（`VK-RAST-CLIP-CULL`）保留原值并另写 0/1。
- 几何输出的槽偏移（`VK-RAST-CLIP-GSIO`）保证 poly 拆段时偏移是常量。
- 固定槽与个数 sysval（`VK-RAST-CLIP-SLOT`）统一两端布局与运行时开关。
- 片元阶段的两组判断（`VK-RAST-CLIP-FS`）做实际丢弃。

## VK-RAST-CLIP-SPLIT 两组独立 vec4 槽

### 触发条件

每个顶点、几何与片元着色器在预光栅化阶段运行一次。没有距离数组的程序返回"没有改动"。

### 流程

Vulkan runtime 在把 NIR 交给 PanVK 前先做 `nir_gather_clip_cull_distance_sizes_from_vars` 与 `nir_merge_clip_cull_distance_vars`：剔除变量被挪到 `CLIP_DIST0 + clip_size / 4`，并用 `location_frac` 记录混合槽内的起始分量（`src/vulkan/runtime/vk_nir.c`、`src/compiler/nir/nir_clip_cull_distance_io_utils.c`）。不能再按"两个变量仍在原槽"的前提直接调用上游 vec4 lowering，否则 cull-only 会被当成 clip。

`panvk_nir_lower_clip_cull_distance_to_vec4s` 先在 PanVK 本地把剔除变量恢复到 `CULL_DIST0`、`location_frac=0`（`restore_merged_cull_vars`），再分两次复用上游 lowering，让 clip 与 cull 各自得到独立 vec4 数组。所有 deref 仍指向原变量，应用的访问不用另写一套下标换算。

找变量按位置与个数，不按名字：真实应用的 SPIR-V 不带 `OpName`（`glslc -O` 与 CTS 的 glslang 都不写），内建变量在 NIR 里没有名字，按名字匹配会让整条降低链静默落空。恢复时用 shader info 里 merge 前按位置收集的两组个数区分"只有一组"的歧义，并补齐两个内建名，后面按名字的两趟上游 lowering 照旧工作；几何着色器的输入与输出各找一遍（`find_distance_var`、`clip_cull_variable_modes`）。

恢复剔除输出的位置时，流输出表（`nir_shader::xfb_info`）跟着改（`restore_merged_cull_xfb`）。runtime 收集流输出表排在合并之后，表里第 i 个剔除距离记在合并数组的第 `clip_size + i` 个分量，即 `CLIP_DIST0 + (clip_size + i) / 4` 的第 `(clip_size + i) % 4` 个分量；恢复之后它在 `CULL_DIST0 + i / 4` 的第 `i % 4` 个分量。表里一项捕获同一个位置上连续的几个分量，换算后分在两个剔除槽的项拆成两项；裁剪距离与其它输出的项不变。表不改时，几何链按表去读 `CLIP_DIST` 槽里没有写过的分量，流输出缓冲里的剔除距离是 0。捕获的做法见[变换反馈的设计](../../gs-tess-so/transform-feedback/design.md)的"捕获裁剪距离与剔除距离"一节。

- VS/GS 输出：`CLIP_DIST0/1` 只装裁剪距离，`CULL_DIST0/1` 只装剔除距离。
- GS 输入：变成 `[顶点][vec4 槽]` 的二维数组，poly 拆段前不再是紧凑标量输入。
- FS 输入：应用自己读取距离时也换成两组独立 vec4 数组，动态下标由上游 lowering 保留；FS 不做剔除插值量转换（`panvk_vX_shader.c`）。
- 没有距离数组的程序返回"没有改动"，软件与硬件变体共用同一份降低后的 NIR。

### 并发与加锁

后处理在着色器编译线程内进行，NIR 由该次编译独占，不加锁。

## VK-RAST-CLIP-CULL 剔除插值量

### 触发条件

顶点或几何着色器有 `gl_CullDistanceMESA` 输出时运行。输入与片元阶段应用自己读取距离不做这一步。

### 流程

VS/GS 接着运行 `panvk_nir_lower_vs_cull_distances`。写 `gl_CullDistanceMESA`（`CULL_DIST0/1`）的语句按原样保留；每条这样的写后面加一条写 `panvk_CullInsideMESA` 的语句，值是同一组分量的"距离 ≥ 0 ? 1 : 0"，下标与写掩码沿用原语句。常量与动态槽下标都直接沿用，不先把动态下标展开成 if-else 树。

插值量的两个槽是 `VARYING_SLOT_CULL_PRIMITIVE`（= `BOUNDING_BOX0`，槽号 28）与下一槽（29），与 Asahi 放这组插值量的槽相同；第 i 个剔除距离在第 i / 4 个槽的第 i % 4 个分量（`panvk_clip_cull.h` 的 `PANVK_CULL_INSIDE_SLOT0`、`_SLOT1`）。这两个槽在 Vulkan 里只出现在细分控制着色器的输出与网格着色器里，本驱动两样都不报。

原值不能换掉：片元着色器读 `gl_CullDistance`、几何着色器读 `gl_in[].gl_CullDistance` 得到的必须是应用写的距离。CTS 的 `clipping.user_defined.clip_cull_distance*.fragmentshader_read` 把读到的剔除距离写进颜色核对；`vert_geom` 组的几何着色器还拿顶点段写的 0.1 做比较。把 `CULL_DIST0/1` 换成插值量时这些读取得到 0 或 1。

个数以外的分量没有语义，片元端按"距离序号小于剔除个数"的门槛挡住。没有剔除输出的程序这一步返回"没有改动"，也不建插值量变量。调用点在各变体的 `nir_assign_io_var_locations` 之前，GS 则必须在 poly 拆段之前（`panvk_vX_shader.c`）。

### 并发与加锁

同 Split：编译线程内独占 NIR。

## VK-RAST-CLIP-GSIO 几何输出的槽偏移

### 触发条件

几何着色器的 NIR 进入 `panvk_nir_lower_gs` 时运行，先于 poly 拆段。

### 流程

poly 拆段时按"位置 + 槽偏移"找输出变量、统计分量数，对 `store_output` 的偏移直接取 `nir_src_as_uint`（`src/poly/nir/poly_nir_lower_gs.c` 的 `collect_components`、`lower_store_to_var`）。两种来路会留下非常量偏移：

- 输出数组用动态下标写。
- 常量下标在多槽变量上：`nir_lower_io` 给的偏移是 `iadd(0, n)` 一类没折叠的算式，只有单槽变量才直接给立即数（`src/compiler/nir/nir_lower_io.c`）。裁剪或剔除距离超过 4 个时 vec4 数组占两个槽，就是这一种。

`panvk_nir_lower_gs_io` 因此在降 I/O 之前把输出的间接 deref 展开成 if-else 树，降完做一遍常量折叠；输入不展开，poly 按"位置 + 偏移"算地址读顶点输出缓冲，偏移可以是变量。

这一段单独划为一个微模块，不并入「两组独立 vec4 槽」：那一组只在有距离数组时恢复裁剪与剔除的形状，而这一段对任何进入 `panvk_nir_lower_gs` 的几何着色器输出都运行，是 poly 拆段的前提；两者的触发条件与失败模式不同，合并后定位不到是哪一步让偏移变成非常量。离线单测 `panvk_godot_spv` 的 `test_cts_vert_geom_distances` 单独经过这一段：去掉展开与折叠后 `clip_distance.vert_geom.5` 在拆段处触发 `nir_src_is_const` 断言，加上后五组都编得出（见 [testing.md](testing.md)）。函数约 38 行（连同注释 66 行），低于微模块约 100 行的下限，但不再细分。

### 并发与加锁

同 Split。

## VK-RAST-CLIP-SLOT 固定槽与个数 sysval

### 固定槽

编译器排 varying 缓冲时，特殊槽排在一般槽之前，每个 16 字节，偏移按 `fixed_varying_mask` 算（`bifrost_compile.c`）。掩码为 0 时 `CLIP_DIST0`、`CLIP_DIST1`、`CULL_DIST0/1` 与 `VARYING_SLOT_VAR0` 都落到偏移 0，顶点阶段写的距离会与应用的第一个 varying 撞车——视口号占固定槽的理由相同（见[多视口与裁剪数组的设计](../viewports/design.md)的"视口号占 varying 缓冲的固定槽"一节）。

应用打开 `shaderClipDistance` 时 `CLIP_DIST0/1` 排进固定槽，打开 `shaderCullDistance` 时 `CULL_DIST0/1` 与两个插值量槽排进固定槽（`panvk_clip_cull_fixed_varying_mask`）。顶点阶段、片元阶段与绘制准备用同一个判断给出的掩码，只看能力位，不看各阶段写了或读了什么（`panvk_vX_shader.c`、`csf/panvk_vX_cmd_draw.c`）。`CULL_DIST0/1` 必须跟着 `shaderCullDistance` 进掩码，不然它们与 `VAR0` 同偏移：掩码只有 `CLIP_DIST0/1` 两位时，槽 19 的偏移是 16 × popcount({17,18}) = 32 字节，与 `VAR0` 一样。

特殊槽按槽号从小到大排：`CLIP_DIST0` 是槽号 17、`CLIP_DIST1` 是 18、`CULL_DIST0` 是 19、`CULL_DIST1` 是 20，视口号是 23，朝向是 24，两个插值量槽是 28、29，都排在 `VARYING_SLOT_VAR0`（32）之前。两个能力都打开、多视口也打开时的槽次序：

| varying | 缓冲内槽 | 缓冲内偏移 |
|---|---|---|
| `CLIP_DIST0` | 0 | 0～15 |
| `CLIP_DIST1` | 1 | 16～31 |
| `CULL_DIST0` | 2 | 32～47 |
| `CULL_DIST1` | 3 | 48～63 |
| 视口号（multiViewport 也打开时） | 4 | 64～79 |
| 剔除插值量 0～3 | 5 | 80～95 |
| 剔除插值量 4～7 | 6 | 96～111 |
| `VARYING_SLOT_VAR0` 起的一般 varying | 其后 | 接在固定槽后 |

`fillModeNonSolid` 也打开时朝向槽（24）排在视口号与插值量槽之间，插值量槽与一般 varying 各往后挪一个槽。只打开一个能力时只有那一组的槽占位，另一组的槽不排进掩码（只开剔除时 `CULL_DIST0/1` 占槽 0、1，插值量占槽 2、3；顶点端写的偏移与片元端读的偏移由同一个算式给出，单测逐项核对）。掩码为 0 时（两个能力都没打开）槽号与不打开这两个能力时相同。

片元着色器读 varying 用 `LD_VAR_BUF_IMM` 时，立即数是 8 位字节偏移，只寻得到缓冲的前 16 个槽（`compiler/bifrost/valhall/ISA.xml`）。偏移按位置算，固定槽越多，一般 varying 越早越界，见 README 的"限制"。

### 个数 sysval

个数放在图形 sysval 里（`panvk_shader.h`）：

| 字段 | 位宽 | 含义 |
|---|---|---|
| `fs_clip_cull.clip_count` | 32 | 这次绘制要判的裁剪距离个数；0 表示不判 |
| `fs_clip_cull.cull_count` | 32 | 这次绘制要判的剔除距离个数；0 表示不判 |

绘制准备每次绘制都填一遍（`panvk_vX_cmd_draw.c`）：

- 有几何着色器时取几何着色器声明的个数：rast 段逐个输出顶点重运行的就是它的程序。内部直通几何着色器的 NIR 自带这两个数（从键里填，`panvk_passthrough_gs.c`），应用的几何着色器从 SPIR-V 取（`panvk_vX_shader.c`）。
- 没有几何着色器、有域着色器时取域着色器声明的个数：硬件顶点阶段运行的是域着色器的硬件变体。顶点着色器写不写距离都不影响。
- 两者都没有时取顶点着色器的 `clip_distance_array_size` 与 `cull_distance_array_size`。
- 三条的次序是纯函数 `panvk_clip_cull.h` 的 `panvk_clip_cull_count_stage`。元操作的绘制按没有几何与细分阶段处理。
- 值没变时 `set_gfx_sysval` 不置脏位，命令流不多出指令；没编进这两段代码的片元着色器不读这两个字，按下标掩码后不会因此多写推常量。

### 能力没打开时

- 顶点阶段：应用声明不了 `gl_ClipDistance` 与 `gl_CullDistance`（能力位是假），进来的程序没有这些数组，两步降低都返回"没有改动"。
- 片元着色器：不调用这一步，不加输入、不加丢弃，掩码不加位。二进制与本模块改动之前的那一次编法（单测把它冻结成基线路径）逐字节相同，单测核对。
- 命令流：`clip_count` 与 `cull_count` 恒为 0；sysval 按下标掩码，没有着色器读它时不写推常量。

### 能力与上限

`shaderClipDistance`、`shaderCullDistance` 报 true；`maxClipDistances`、`maxCullDistances` 各 8，`maxCombinedClipAndCullDistances` 8（`panvk_vX_physical_device.c`）。只在 v10 且 `RK_VK_GS` 非 0 时报（与 `multiViewport` 同一个开关），`RK_VK_GS=0` 时全部回到假与 0。合计 8 也是编译侧的形状前提：裁剪加剔除一共最多 8 个距离，恰好装进四个 vec4 槽。

## VK-RAST-CLIP-FS 片元阶段的两组判断

### 触发条件

片元着色器编译时，按 `shaderClipDistance`、`shaderCullDistance` 两个能力位各插一段。运行时由 `clip_count`、`cull_count` 决定这一次绘制走不走。

驱动内部建的片元着色器（公共 meta 层的拷贝、清除与位块传送，帧缓冲预载；NIR 的 `info.internal` 为真）不插，判定是 `panvk_fs_wants_clip_cull_checks`。原因有两条：它们配的顶点着色器不写这两种距离，两个个数恒为 0，判断不会执行；内部着色器不能有辅助线程，诊断开关 `RK_VK_CULL_DERIV=1` 打开时剔除距离的判断带导数，缓冲到图像拷贝的片元着色器在辅助线程里会按区域外的坐标读缓冲，见[计算的设计](../../commands/compute/design.md)的"缓冲到图像的拷贝"。固定槽的掩码不受影响，仍只看能力位。

### 流程

`panvk_nir_lower_fs_clip_distances` 在片元着色器里加两组判断，各自在自己的"个数不为 0"分支里：

裁剪距离（应用打开 `shaderClipDistance` 时编进）：

1. 两个逻辑 vec4 输入位于 `CLIP_DIST0/1`，按位置插值。应用已有输入可以是独立 vec4、紧凑标量数组或 vec4 数组；缺省时驱动新建 vec4 输入。
2. 读个数 sysval（32 位）；个数为 0 时整段跳过。
3. 8 个距离逐个判：距离小于 0，并且"距离序号小于个数"，取或。个数以外的槽不参与判断。
4. 有任一条件成立就丢弃。

剔除距离（应用打开 `shaderCullDistance` 时编进）：

1. 两个逻辑 vec4 输入位于插值量的两个槽（28、29），按线性（不透视）插值。这两个输入总是驱动新建；应用读 `gl_CullDistance` 用的是 `CULL_DIST0/1` 上它自己的输入，驱动不改它的值与插值方式。
2. 读剔除个数 sysval（32 位）；个数为 0 时整段跳过。
3. 每个槽读三次：像素中心一次，中心右移 7/16 像素、中心下移 7/16 像素各一次。后两次用 `nir_interp_deref_at_offset`，即 `interpolateAtOffset` 的读法。
4. 8 个插值量逐个判：三个点上的值都为 0，并且距离序号小于剔除个数。
5. 有任一条件成立就丢弃。

`load_fs_slot` 按变量形状读取：独立 vec4 直接读，vec4 数组按元素读，紧凑标量数组逐个分量读；不能对整个数组执行 `nir_load_var`，否则会在 `glsl_get_bit_size` 触发"unknown base type"断言。与应用共用输入的只有裁剪距离一组。两组共用"片元可能被丢弃"的后端路径（`fs.uses_discard` 置位）。

### 性能代价：深度与模板的提前更新和 FPK

`fs.uses_discard` 是编译期的静态位，与这次绘制运行时的两个个数无关。应用打开 `shaderClipDistance` 或 `shaderCullDistance` 后，应用的每个片元着色器都带这一位，即使这次绘制的裁剪与剔除个数都为 0：

- 后端（`pan_compiler.c`）据此置 `can_discard` 与 `sidefx`，`can_fpk`（前向像素剔除，FPK）为假：被后面不透明图元盖住的片元不能在着色之前剔掉。
- 提前深度与模板判断（`pan_earlyzs.c` 的 `analyze`）按"覆盖掩码由着色器决定"处理：写深度、写模板或开着遮挡查询的绘制，深度与模板的更新一律改为着色之后（`MALI_PIXEL_KILL_FORCE_LATE`）。深度与模板的测试本身仍可提前，没写深度与模板的绘制不受影响。声明了 `early_fragment_tests` 的片元着色器不受影响。
- DXVK 与 vkd3d-proton 建设备时打开这两项与 `multiViewport` `[推断]`（多视口的同类代价见[多视口与裁剪数组](../viewports/design.md)）。在这两层之上运行的 D3D 程序，所有写深度的绘制因此都失去提前更新与 FPK。深度密集、前后遮挡多的场景帧时间上升，幅度要在开发板上实测：同一场景分别以打开与不打开这两项建设备，比较帧时间；或用 `PANVK_DEBUG=trace` 读 DCD0：打开时只有 `zs_update_operation` 在写深度、写模板或开遮挡查询的绘制上变为 `Force Late`，`pixel_kill_operation` 不变（`pan_earlyzs.c` 的 `analyze` 只按丢弃把更新改到着色之后，剔除只在着色器写深度或模板、或有全局写入时改到着色之后）。
- 只让真正需要的绘制付这份代价，要按"光栅化前的最后一个阶段写不写距离"编两个片元变体、在绘制时选。片元着色器编译时不知道配对的光栅化前阶段，两个变体要进着色器缓存与管线缓存的键，本模块现在不这样做。

### 剔除判断不用导数

只看片元自己位置上的插值量不够。图元边上的片元，对面那个顶点的权重是 0：只有那个顶点在内侧时，这里的插值量也是 0，而图元不该丢。两个三角形共用的对角线正好过像素中心时，这种片元成行出现。

插值量在屏幕上是仿射函数（不透视插值），或两个仿射函数的比值（后端没有给这个槽乘片元坐标的 w 时）。仿射函数在三个不共线的点上都为 0，就处处为 0。片元着色器因此在像素中心 `(0, 0)`、`(7/16, 0)`、`(0, 7/16)` 三个点上各求一次值，三处都为 0 才丢弃。7/16 在设备报的 `minInterpolationOffset`、`maxInterpolationOffset`（−0.5 与 0.5）之内，是 1/256 像素的整数倍（硬件按 8 位小数的定点数取偏移），取范围内尽量大的值（`panvk_clip_cull.h` 的 `PANVK_CULL_PROBE_OFFSET`）。

后两个点的读取是 `LD_VAR_BUF_IMM` 的 explicit 采样方式：硬件按图元的平面方程在给定偏移上求值，不取邻近像素的值（`compiler/bifrost/bifrost_compile.c` 的 `bi_varying_src0_for_barycentric`）。

Asahi 的片元一侧用屏幕空间导数判"某处为 0 且导数为 0"。本驱动不用，原因：

- 有导数的片元着色器，`nir_shader_gather_info` 置 `fs.needs_coarse_quad_helper_invocations`，编译器记成 `contains_barrier`，驱动写进着色器程序描述符的 `requires_helper_threads`。硬件于是为 2×2 像素块里没被图元覆盖的像素也执行一遍着色器（辅助线程）。
- 这段判断按能力位编进每个应用片元着色器。用导数时，应用一打开 `shaderCullDistance`，它的每个片元着色器都带辅助线程，不用剔除距离的绘制也一样。
- 辅助线程多出执行开销；按片元坐标算地址读内存的着色器，在图元之外的像素上还会读到没有映射的地址，GPU 页错误，设备丢失。

加了这段判断的片元着色器，自己不用导数、不做隐式细节层次的纹理采样时，`requires_helper_threads` 为假。应用自己用导数的片元着色器照旧要辅助线程。

诊断开关 `RK_VK_CULL_DERIV=1`（进程启动时读一次，编译着色器时生效）把后两个点的值换成 x、y 两个方向的导数，判据变回"插值量为 0 且两个导数都为 0"，片元着色器因此带辅助线程。只用于在开发板上对照按偏移求值的读法。

### 并发与加锁

编译期的注入在着色器编译线程内进行，NIR 由该次编译独占。

## 依赖的原因

- 依赖编译器排 varying 缓冲：槽偏移的算式在 `bi_varying_base_bytes`，驱动两处按同一算式镜像（`bifrost_compile.c`）。
- 依赖[多视口与裁剪数组](../viewports/README.md)的固定槽算式（`panvk_varying_byte_offset`），两个模块共用同一套固定槽。
- 验证上的被依赖：`vkgeom -raster` 的裁剪与剔除距离用例按本模块的做法判。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 裁剪与剔除各降成独立 vec4 数组 | runtime 把剔除变量合并到 `CLIP_DIST0 + clip_size/4` 并用 `location_frac` 记起始分量，直接调用上游 lowering 会把 cull-only 当成 clip | 沿用 runtime 的合并形状 | `panvk_nir_lower_clip_cull_distance_to_vec4s`；`src/vulkan/runtime/vk_nir.c` |
| 找距离变量按位置与个数，不按名字 | 真实 SPIR-V 不带 `OpName`，内建变量在 NIR 里没有名字，按名字匹配会让降低链静默落空 | 只按 `gl_ClipDistance`、`gl_CullDistance` 名字找 | `panvk_clip_cull.c` 的 `find_distance_var` |
| 剔除距离保留原值，插值量另占两个槽 | 片元读 `gl_CullDistance` 与几何读 `gl_in[].gl_CullDistance` 必须是应用写的值；把 `CULL_DIST0/1` 换成插值量会让这些读取得到 0 或 1 | 把 `CULL_DIST0/1` 改写成插值量 | `panvk_nir_lower_vs_cull_distances`；CTS `fragmentshader_read` 用例 |
| 几何输出的间接 deref 先展开成 if-else 树，降完折叠常量 | poly 拆段直接取 `nir_src_as_uint`；动态下标与多槽变量的 `iadd(0, n)` 偏移会让它得到非常量 | 让 poly 接受变量偏移 | `panvk_nir_lower_gs_io`；`src/poly/nir/poly_nir_lower_gs.c` |
| 距离与插值量按能力位统一进固定槽掩码 | 掩码为 0 时槽号 17～20、28、29 与 `VAR0` 同偏移，顶点写的距离会盖住应用的第一个 varying；两端分开算会排出不同布局 | 只在顶点端加固定槽 | `panvk_clip_cull_fixed_varying_mask`；`bifrost_compile.c` |
| 剔除判断在像素内三个点上求值，不用屏幕空间导数 | 导数让每个应用片元着色器都带辅助线程：多出执行开销，按片元坐标读内存的着色器在图元外的像素上页错误。按偏移求值由硬件按平面方程算，不要邻近像素 | 照 Asahi 判"某处为 0 且导数为 0"；只看像素中心的值（图元边上、对面顶点是唯一在内侧的顶点时误丢） | `panvk_nir_lower_fs_clip_distances`；`compiler/bifrost/bifrost_compile.c` 的 `bi_varying_src0_for_barycentric` |
| 个数用运行时 sysval，编译时只决定编不编 | 管线库允许片元着色器与顶点阶段分开编，编译时不知道绘制会声明几个距离 | 按管线创建时的个数内联成常数 | `panvk_nir_lower_fs_clip_distances`；`panvk_vX_shader.c` |

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
