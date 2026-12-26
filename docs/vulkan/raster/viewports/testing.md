# 多视口与裁剪数组的测试

本文件写两组测试：模块的离线单测（组名 `panvk_viewport_array`），以及 `vkgeom -raster` 组里多视口的 10 个用例（视口个数 1、2、4、16 各两项，加一个视口号越界项与一个域着色器写视口号的项），再写开发板切片与判据汇总。模块的做法与限制见 [README.md](README.md)，算式见 [design.md](design.md)。

## 离线单测

组名 `panvk_viewport_array`，只在 x86_64 主机、开了单测时编。单测直接调模块里的两个后处理和算式，不建设备、不运行命令流。

运行方法：`pwsh -File mesa\build.ps1 -Arch x64 -Test -BuildDir mesa\build\x64` 会连同其他单测一起运行；单独运行用

```
mesa\build\x64\src\panfrost\vulkan\tests\panvk_viewport_array_test.exe
```

结果：末行 `RESULT pass (0 failure(s))`，退出码 0。

| 用例 | 覆盖什么 |
|---|---|
| `test_record_format` | 一条视口记录 32 字节、scale 在 0、offset 在 16 |
| `test_viewport_records` | 记录的 scale、offset 算式（含深度范围下限、两个深度约定） |
| `test_no_viewport_index` | 不写视口号的顶点着色器：先按真实驱动次序补写常量 0 并完成 I/O lowering，再运行视口 lowering；NIR 逐字不变，不新增 `load_global` |
| `test_varying_slot_count` | 板上全能力输入：6 个固定槽加 1 个一般颜色必须是 7 槽；VS/FS 一般槽数不同取较大值；无固定槽保留旧 `max(output_count,input_count)` |
| `test_writes_viewport_index` | 视口号写常数 0、3、16（越界）与取自实例号：按号取记录，越界选 0 号 |
| `test_index_and_count_table` | 视口号与活动视口个数的换算表（1、2、16 个视口） |
| `test_index_rule_nir` | 着色器里取下标的规则：用常量视口号 0、1、15、16、`0xFFFFFFFF` 与常量活动视口个数 0、1、2、16 调 `panvk_nir_viewport_array_index`，核对折叠出的下标。视口号小于个数时取它自己，否则取 0；15 与 16 在 1 个视口下都取 0 |
| `test_viewport_array_needed` | 视口数组的分配判定：没有读者的单视口绘制不分配；多于一个视口时分配；顶点、外壳、域、几何、片元五个阶段各自单独当读者时都分配（其中"1 个视口、读者只有域着色器"是一致性测试 `shader_viewport_index.tessellation_shader_1` 的输入）；元操作的绘制不算应用留下的外壳、域、几何着色器 |
| `test_fs_multiviewport_nir` | 片元着色器加的那段：视口号输入按平面插值、两个 sysval 各读一次、越界选 0、丢弃指令在运行时开关的 `if` 里、`uses_discard` 置上、NIR 通过校验 |
| `test_fs_binary_without_multiviewport` | 能力不打开时二进制与"起点"逐字节相同：起点是测试里冻结的、本模块引入之前那条编法（0 掩码、不运行新代码），与当前驱动路径的镜像从同一份 NIR 克隆编出后比对；同一份还核对没有丢弃与全局读；打开时二进制不同 |
| `test_viewport_scissor_box` | 一个视口的裁剪框算式：裁剪框在视口内、高为负、裁剪框比视口大时给出闭区间；宽为 0、高为 0、两个矩形不相交、只共一条边（右半视口配左半裁剪框）、视口整个在帧缓冲左边之外时报告没有像素并给出反向框；超出寄存器范围的上界夹到 65535 |
| `test_viewport_scissor_state` | 一次绘制的全部裁剪框，对着规范逐像素核对。输入是一致性测试 `dEQP-VK.pipeline.*.extended_dynamic_state.*` 里 `2_viewports`、`1_full_viewport`、`2_viewports_switch`、`2_viewports_switch_clean`、`2_scissors`、`1_full_scissor`、`2_scissors_switch`、`2_scissors_switch_clean` 绘制时生效的视口与裁剪框（帧缓冲 64×64），另加一个视口为空一个有像素、单视口裁剪框宽为 0（应用打开与没打开 `multiViewport` 各一条）、单视口只共一条边、高为负的视口。对帧缓冲的每个像素、每个视口比两个结论：规范（像素在"视口 ∩ 该视口的裁剪框"里）与驱动（没有两面剔除、像素在硬件框里、片元着色器的逐视口判断不丢弃它）。两条 `switch_clean` 要求全部像素都不产生片元、`culls_all` 为真、硬件框是 `(0,0)` 一格且不是反向框 |
| `test_viewport_dirty` | 视口与裁剪框的判脏。脏位按运行时设置动态状态的规则置（个数值不同才置，数组只比较这次覆盖的几项）。序列：两个视口 → 一个 → 原来的两个，后两步只有视口个数的脏位，两个判定都必须为真；只换裁剪框的次序时视口的判定为假、裁剪框的判定为真；原值重设时两个判定都为假 |
| `test_late_viewport_index` | 视口号在位置之后才求得：直接按后处理看到的形态建（先写位置，再写视口号），视口号分别来自 `load_ssbo`、分支里的两条写（`load_ssbo` 与常数）、位置与视口号都写在分支里；按后处理的次序运行 `nir_opt_sink`、`nir_opt_move`、`pan_nir_order_position_after_viewport_index`、视口变换与取数之后，两条视口 sysval 都换成按号取，末尾块先写视口号再写位置，只剩一条位置写与一条视口号写，NIR 通过校验（含定义支配使用）。另有一条视口号是常数 0：次序与取数都不做 |
| `test_cts_viewport_index_shape` | 一致性测试里写视口号的两种程序，按驱动送到后处理时的形态建（I/O 已降成 `store_output`），先运行完整的 `pan_postprocess_nir`，再运行取数：顶点着色器按 `vktDrawShaderViewportIndexTests.cpp` 写 `gl_VertexIndex / 6`、颜色与位置（域着色器的硬件变体同形）；几何着色器的 rast 段按 `ViewportArray.geom` 从顶点输出缓冲读回三个输入顶点（四分量全局读），各算 `round(z * 3)`，用 `bcsel` 按本线程要输出的顶点号选出。取数之前先核对形态：视口号写的源是排在 `load_viewport_scale` 之后的 `mov`。取数之后两条视口 sysval 一条不剩，数组地址读两次，两组越界判断（`ult` 比活动视口个数）与越界选 0 的 `bcsel` 里的视口号顺着 `mov` 都是视口号写的源值，NIR 通过校验。取数不顺着 `mov` 取值时，这两例各有 5 条断言失败，并写出 `not dominated by the viewport index` 一行 |
| `test_init_viewport_index_stages` | 没写视口号的顶点、域着色器在入口块开头补一条"视口号 = 0"，降 I/O 后写进视口号槽的仍是常量 0；几何着色器发射 3 个与 6 个顶点时每条发射指令前各补一条；自己写了视口号 15 的域着色器 NIR 不变；外壳与片元着色器不补。前提一并核对：两个视口、没有读者的绘制也要逐视口判 |
| `test_viewport_depth_clamp` | 逐视口深度范围与片元着色器里按视口号夹深度那一段：3 个视口范围相同时 `per_viewport` 为假、并集就是每条、片元着色器那一位不置（只走寄存器）；视口 0 是 `[0, 0.25]`、视口 1 是 `[0.75, 1]` 时置上，深度裁剪开着（没有夹取）或不只 1 个视口为假时不置；记录按视口号写出后同一个深度 0.5 在 0 号视口夹成 0.25、在 1 号视口夹成 0.75，按并集夹则两个都是 0.5，范围里的值不动；倒置的范围按小到大换过来；`minDepth == maxDepth` 且开深度裁剪时套 37.7E-06 的下限。片元着色器经这一遍之后：深度输出位置置上、读一次插值深度、一条 8 字节全局读（两个分量）、一条 `fmin` 加一条 `fmax`、下标乘记录步长一次、末尾只剩一条深度写；程序自己写了深度时不再读插值深度，自己的写折进那一条夹过的写里；`EarlyFragmentTests` 打开时整段不做；深度写是 16 位（形态不认识）时不改写、不补深度输出，pass 返回假、程序原样；顶点着色器不受影响 |

`test_fs_multiviewport_nir` 与 `test_fs_binary_without_multiviewport` 只覆盖片元着色器，`test_viewport_scissor_box` 与 `test_viewport_scissor_state` 只核对裁剪框的算式，`test_viewport_array_needed` 与 `test_viewport_dirty` 只核对判定函数，其余用例覆盖顶点阶段与记录算式。驱动收集读者掩码的循环、逐视口裁剪框数组的分配与两个 sysval 的填写、两面剔除写进 `DCD0` 不在这里，靠下面 `vkgeom -raster` 的用例与一致性测试在开发板上看。

`test_viewport_scissor_state` 里片元着色器的判断是按 `panvk_nir_lower_fs_viewport_scissor` 的无符号比较在测试里另写的一份，硬件一侧按"闭区间内的像素才光栅化、两面剔除时不光栅化"建模。两面剔除对点与线是否生效，单测核对不到。

## 用例

| 项 | 视口号由谁写 | 视口个数 | 画什么 | 判据 |
|---|---|---|---|---|
| `raster-vport-vs1` | 顶点段，取 `gl_InstanceIndex` | 1 | 1 个实例，1 个三角形 | 见下 |
| `raster-vport-gs1` | 几何段，取 `gl_PrimitiveIDIn` | 1 | 1 个图元，1 个三角形 | 与上一项相同 |
| `raster-vport-vs2` | 顶点段 | 2 | 2 个实例，每个 1 个三角形 | 见下 |
| `raster-vport-gs2` | 几何段 | 2 | 2 个图元，每个 1 个三角形 | 与上一项相同 |
| `raster-vport-vs4` | 顶点段 | 4 | 4 个实例，每个 1 个三角形 | 见下 |
| `raster-vport-gs4` | 几何段 | 4 | 4 个图元，每个 1 个三角形 | 与上一项相同 |
| `raster-vport-vs16` | 顶点段 | 16 | 16 个实例，每个 1 个三角形 | 见下 |
| `raster-vport-gs16` | 几何段 | 16 | 16 个图元，每个 1 个三角形 | 与上一项相同 |
| `raster-vport-oor` | 顶点段，写常数 15 加实例号 | 1 | 2 个实例，写的视口号是 15 与 16（都越界） | 见"视口号越界"一节 |
| `raster-vport-tes1` | 域段，取 `gl_PrimitiveID` | 1 | 细分管线（没有几何段），1 个三角形补丁，细分级别 2 | 见"域着色器写视口号"一节 |
| `raster-vport-depthclamp` | 顶点段，写实例号 | 2 | 2 个实例；两个视口的深度范围不同（[0, 0.5] 与 [0.5, 1]），顶点段把 z 取 1.5 | 见"深度夹取"一节 |

视口个数取 1、2、4、16 四档（`vkgeom.c` 的 `rast_vp_counts`）。n 个视口排成网格：1 个是 64×64 一个；2 个是两列一行的 32×64；4 个是 2×2 的 32×32；16 个是 4×4 的 16×16。

- 每个视口配一个只覆盖它左半的裁剪框：宽取视口宽的一半、高取视口全高。
- 三角形的三个顶点在裁剪体外（NDC 的 `(-1,-1)`、`(3,-1)`、`(-1,3)`），可见部分正好铺满视口。一个图元涂满一个视口，读回只剩下"视口 ∩ 该视口的裁剪框"。
- 顶点段那条路画 `n` 个实例；几何段那条路一个图元只能写一个视口号，传 `3n` 个顶点、按图元号各写一个视口号。

判据：n 个矩形 `[x, x+vw/2) × [y, y+vh)` 内是绿色，矩形外是清屏色，矩形边界 1 像素不判。矩形由程序按像素坐标算好交给逐像素比对。

两种常见错法都判不通过：

- 裁剪框按所有视口的并集取：矩形以外多出颜色。
- 一律按 0 号视口的视口与裁剪框取：1、2 档只有 0 号矩形对得上，4、16 档后几个矩形的位置不对。

## 视口号越界

`raster-vport-oor` 只设 1 个视口 `(0,0,32,32)`、1 个裁剪框 `(0,0)-(16,32)`，顶点段给两个实例写视口号 15 与 16；实例 1 的顶点段把位置压到 NDC 的下半，按 0 号视口画出来时上半是实例 0 的绿、下半是实例 1 的橙。

两个实例分两次绘制发出：第一次 `vkCmdDraw(3, 1, 0, 0)` 取顶点 0～2（绿），第二次 `vkCmdDraw(3, 1, 3, 1)` 取顶点 3～5（橙），第二次写的视口号是 16，因为 `gl_InstanceIndex` 含 `firstInstance`。顶点缓冲按顶点取，一次绘制的各个实例读到同一组顶点，颜色相同，分不出实例 1 画了没有。

规范只说视口号要小于 `viewportCount`，越界怎么处理留给实现，判据分两条：

- 驱动是 PanVK 时按本项目的做法判：越界按 0 号视口取。读回必须是 `(0,0)-(16,32)` 里上半绿（40,200,70）、下半橙（240,140,40），或者整幅清屏色（越界被丢弃）；别的结果判不通过。
- 别的实现画到哪块矩形都算通过，只要求不崩、像素值只有清屏色与本用例的两种图元颜色。出现第三种颜色判不通过。

PanVK 的认法：`VkPhysicalDeviceDriverProperties.driverID` 等于 `VK_DRIVER_ID_MESA_PANVK`，或驱动名、设备名里有 `panvk`（不分大小写）。驱动属性的查询按 Vulkan 1.2 核心或 `VK_KHR_driver_properties` 开，两者都没有时只看设备名。

非 PanVK 设备上，测试行之后另输出一行信息行，写出两种颜色的像素数与包围盒，并说明图元落在 0 号视口矩形（`(0,0)-(32,32)`）之内还是之外。例：Intel 上 `green 512 px in x 0..15 y 0..31 ... so it used viewport 0`，NVIDIA 上 `green 384 px in x 0..55 y 16..63 ... so it used another viewport`。这一行是信息，不参与判定。

## 域着色器写视口号

`raster-vport-tes1` 用细分管线（顶点、外壳、域、片元四个阶段，没有几何段），只设 1 个视口 `(0,0,64,64)` 与 1 个裁剪框 `(0,0)-(32,64)`。域着色器写 `gl_ViewportIndex = gl_PrimitiveID`：只画 1 个补丁，写出的视口号是 0，但它在编译期不是常量，驱动要在运行时按号取视口参数。补丁的三个控制点在裁剪体外（NDC 的 `(-1,-1)`、`(3,-1)`、`(-1,3)`），可见部分铺满视口。

`raster-vport-depthclamp` 用带深度附件的渲染通道（颜色附件 R8G8B8A8_UNORM、深度附件 D32_SFLOAT，深度清成 1.0，深度测试 LESS、写深度）。两个视口左右各半幅：0 号视口的深度范围 `[0.0, 0.5]`、1 号 `[0.5, 1.0]`；顶点段写 `gl_Position = vec4(a_pos, 1.5, 1)`，z 在 NDC 的 `[0, 1]` 之外。夹取打开时图元不被 z 裁掉，写进深度缓冲的值按所属视口的 `maxDepth` 夹成 `0.5`（左半）与 `1.0`（右半）：`0.5 < 1.0` 过深度测试，左半是实例 0 的颜色（红）；`1.0 < 1.0` 不成立，右半保持清屏色。夹取关掉时两块都被 z 裁掉，整幅清屏色。判据是这两笔的颜色：左半红、右半清屏色；第二笔整幅清屏色。视口深度范围被忽略（两个都按 `[0, 1]`）时右半会画上图元颜色，不夹取时左半也是清屏色，两种都判不通过。

判据：矩形 `[0,32) × [0,64)` 内是绿色，别处是清屏色，矩形边界 1 像素不判。

这一项对应一致性测试 `dEQP-VK.draw.*.shader_viewport_index.tessellation_shader_1`（域着色器写 `gl_ViewportIndex = gl_PrimitiveID / 2`、1 个视口）。这种绘制里做视口变换的是域着色器的硬件变体，视口多于一个时数组总会分配，只有 1 个视口时才看得出驱动有没有把域着色器计入数组的读者：没有计入时数组地址是 0，GPU 页错误，这一项提交后等待超时或报设备丢失。

## 怎么运行

```
mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000
```

`-raster` 只运行光栅化这一组，共 25 项：本文件 10 项、层号与视图号 3 项、裁剪与剔除 2 项、线框与点 6 项、采样位置 4 项。每项打印一行 `TEST <名字> PASS|FAIL|SKIP`，末行是 `RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"`。画布 64×64、颜色附件 `R8G8B8A8_UNORM`，逐像素比对读回图。

`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序，先运行 `vulkaninfo --summary` 确认。查不通过的位置时加 `-v` 打判定图（`'.'` 对、`'#'` 错、空格不判），加 `-o <目录>` 把读回图存成 BMP。

## 电脑上的结果

命令是 `mesa\tests\out\x64\vkgeom.exe -raster -d <n> --validate -t 10000`；驱动包一列填"电脑上的显卡驱动"，不是本项目的驱动包。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | —（电脑上的 NVIDIA 显卡驱动，api 1.4.325） | `-d 0`（`NVIDIA GeForce RTX 4070 SUPER`）：八个多视口项全 `PASS`；`raster-vport-oor` `PASS`，信息行是 `out-of-range viewport index is implementation-defined ... green 384 px in x 0..55 y 16..63, orange 0 px; outside the viewport 0 rectangle (0,0)-(32,32), so it used another viewport`（NVIDIA 没有按 0 号视口变换）；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 Intel 显卡驱动，api 1.4.323） | `-d 1`（`Intel(R) UHD Graphics 770`）：八个多视口项全 `PASS`；`raster-vport-oor` `PASS`，信息行是 `... green 512 px in x 0..15 y 0..31, orange 0 px; inside the viewport 0 rectangle (0,0)-(32,32), so it used viewport 0`（按 0 号视口与 0 号裁剪框，只画出实例 0）；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-31 | —（电脑上的 NVIDIA 与 Intel 显卡驱动） | 重新运行 `-d 0` 与 `-d 1`，多视口与越界项均 `PASS`；两次都是 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`。warning 是同一个 OBS layer 重复加载提示 |
| 2026-11-11 | —（电脑上的 NVIDIA 显卡驱动 api 1.4.341 与 Intel 显卡驱动 api 1.4.323） | 越界项改成两次绘制、加 `raster-vport-tes1` 之后运行 `-d 0` 与 `-d 1`：两台都是 `RESULT pass=23 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`，`raster-vport-tes1` `PASS`。越界项的信息行：Intel `green 256 px in x 0..15 y 0..15, orange 256 px in x 0..15 y 16..31; inside the viewport 0 rectangle (0,0)-(32,32), so it used viewport 0`（上半绿、下半橙，与 PanVK 判据期望的画面相同）；NVIDIA `green 128 px in x 48..55 y 48..63, orange 256 px in x 0..15 y 16..31; outside the viewport 0 rectangle (0,0)-(32,32), so it used another viewport` |

表中越界项改成两次绘制之前的三行，是在一次绘制发两个实例的写法下运行的：两个实例颜色相同，信息行里橙色都是 0 个像素，不能说明实例 1 画了没有。

两台设备都报 `multiViewport yes (maxViewports 16)` 与 `viewportIndex yes`，`maxViewports` 到得了 16，16 档因此不跳过。两次的 `skip=1` 都是 `raster-sloc-16`（`framebufferColorSampleCounts=0xf` 不含 16 倍），与多视口无关。

## 开发板上要看的项

| 看什么 | 判据 |
|---|---|
| 能力行 `raster capabilities: ... multiViewport yes (maxViewports 16), viewportIndex yes ... out-of-range viewport index follows viewport 0 (PanVK)` | 末尾是 `follows viewport 0 (PanVK)` 才说明认出了 PanVK；显示 `implementation-defined` 时越界项按非 PanVK 的宽松判据走 |
| 缺 `multiViewport`、`maxViewports` 小于档位、或没报 `shaderOutputViewportIndex` | 那一档两项记 `SKIP`，原因写出字段与取值，例：`VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=false, VkPhysicalDeviceFeatures.multiViewport=true, VkPhysicalDeviceLimits.maxViewports=1 (this item needs 2 viewports)` |
| `TEST raster-vport-vs1` … `TEST raster-vport-vs16`、`TEST raster-vport-gs1` … `TEST raster-vport-gs16` | 全 `PASS`：每档的 n 个矩形各就位，别处是清屏色 |
| `TEST raster-vport-gs<1\|2\|4\|16>` 与同档 `-vs` | 同结论：视口号写在顶点段还是几何段，视口与裁剪框的选择结果应当一样 |
| `TEST raster-vport-oor` | PanVK 上 `PASS` 时看前一行的信息：`drawn with viewport 0 and scissor 0`（越界按 0 号视口，上半绿下半橙）或 `the primitives are discarded`（整幅清屏色）。两种都是本项目的做法；画到别处或只画出一个实例时是 `FAIL` |
| `TEST raster-vport-tes1` | `PASS`：左半幅绿、右半幅清屏色。等待超时或设备丢失时，读内核日志 `sched counts (persist)` 一行的 `pagefault` 计数与 `pagefault:` 行的地址：地址在 0 附近说明视口数组没有分配 |
| `TEST raster-vport-depthclamp` | `PASS`：两笔都对——夹取打开时左半幅红、右半幅清屏色，夹取关掉时整幅清屏色。信息行原文 `raster-vport-depthclamp: viewport 0 depth range [0, 0.5], viewport 1 [0.5, 1], vertex z 1.5: …` 写明两个视口的深度范围；缺 `depthClamp`、`multiViewport` 或 `shaderOutputViewportIndex` 时这一项记 `SKIP`，原因里逐个写出四个字段 |
| 两个以上视口、细分管线（没有几何着色器）、域着色器不写视口号的绘制；以及有几何着色器、几何着色器不写视口号的绘制 | 图元按 0 号视口与 0 号裁剪框画全。缺块或整幅清屏色说明视口号槽里不是 0。探针里没有这两种组合的专项，CTS 的 `dEQP-VK.tessellation.*` 与 `dEQP-VK.geometry.*` 在缺省设备（打开全部能力、1 个视口）上不触发逐视口判断 |
| 一致性测试 `dEQP-VK.pipeline.{monolithic,fast_linked_library,pipeline_library}.extended_dynamic_state.*.2_viewports_switch_clean` 与 `2_scissors_switch_clean`（16 条受支持） | 全 `Pass`：每个视口与自己的裁剪框只共 x = 32 一条边，附件必须整张是清屏色。仍然失败时看结果图：只有第 32 列有颜色说明空交集又被收成了一个像素宽；别处有颜色说明逐视口数组或视口个数停在上一次绘制的状态 |
| 同三组的 `*viewport*`、`*scissor*` 其余用例 | 没有新的 `Fail`：这些用例的交集都有像素，硬件框与逐视口框的取值与改动前相同 |
| 带流输出、视口与裁剪框的交集为空的绘制 | 捕获的记录数与交集有像素时相同：全部为空时位置段仍然执行，只在光栅化前两面剔除。探针与本文件列的一致性测试里没有这种组合的专项 |
| 一致性测试 `dEQP-VK.draw.*.shader_viewport_index.*`（`renderpass` 与 `dynamic_rendering` 的三组，顶点、片元、细分三类）与 `dEQP-VK.dynamic_state.*.vp_state.*` 整组 | 没有 `Fail`、`Crash`；曲面细分的用例 `Pass`。驱动日志里没有 `not dominated by the viewport index`：有这一行说明某个写视口号的程序两条视口读留成了 0 号视口，行里的程序名指出是哪一种（`(unnamed)` 是顶点或域着色器，`gs rast` 是几何着色器的 rast 段） |
| 设 `RK_VK_GS=0` 再运行 | 多视口的 11 项都记 `SKIP`：驱动按这个开关把几何着色器、`shaderOutputViewportIndex` 与多视口三项能力一起关掉（`panvk_lvout.h` 的 `panvk_lvout_caps`；`panvk_vX_physical_device.c` 的 `multiViewport` 与 `maxViewports`），能力行是 `multiViewport no (maxViewports 1), viewportIndex no`。八个 `-vs`、`-gs` 项的原因是 `VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=false, VkPhysicalDeviceFeatures.multiViewport=false, VkPhysicalDeviceLimits.maxViewports=1 (this item needs <n> viewports)`；`raster-vport-oor` 的原因是 `VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=false: the vertex stage cannot write the viewport index`；`raster-vport-tes1` 的原因另写 `tessellationShader=false` |`raster-vport-depthclamp` 的原因另写 `depthClamp` 的取值 |

## 开发板切片

上表的一致性测试、`vkgeom -raster` 与 `RK_VK_GS=0` 三项，以及验证记录里的 `fragment_operations.scissor.multi_viewport` 16 条，写成同目录 `board-checks.psd1` 的四个切片，由 `tools\ci\board-run.ps1` 运行。四个切片都画进离屏图像再读回比对，屏幕上不画任何内容。

| 切片 | 运行 | 通过 |
|---|---|---|
| `cts-vpindex` | 一致性测试的两组共 238 条，4 个进程并行，每批 30 条 | 每条都有一行结果；没有 `Fail`、`Crash`，也没有 `Timeout`、`DeviceLost`、`InternalError`、`ResourceError`；细分的 64 条都是 `Pass`；运行脚本以 0 退出；各批的 `.err`、`.out` 里没有 `not dominated by the viewport index`；内核日志没有错误行与页错误。`NotSupported` 只记录 |
| `raster` | ARM64 与 x64 各运行一次 `vkgeom -raster` | 能力行是 `multiViewport yes (maxViewports 16), viewportIndex yes`，末尾是 `follows viewport 0 (PanVK)`；"用例"表的 10 项都 `PASS`；内核日志干净。越界项的信息行（按 0 号视口画还是整个丢弃）与末行只记录 |
| `raster-nogs` | ARM64 上设 `RK_VK_GS=0` 运行一次 `vkgeom -raster` | 驱动日志有 `panvk: geometry shader support disabled (v10, RK_VK_GS=0)`；能力行是 `multiViewport no (maxViewports 1), viewportIndex no`，仍认出 PanVK；10 项都按上表最后一行的原因记 `SKIP`；内核日志干净 |
| `cts-scissor-mv` | 一致性测试 `dEQP-VK.fragment_operations.scissor.multi_viewport.scissor_1`～`scissor_16` 共 16 条，清单前加 `dEQP-VK.info.device`；设 `VK_LOADER_DRIVERS_SELECT=*panfrost*` 只装本驱动 | 16 条都是 `Pass`，没有 `Fail`、`Crash` 与其余硬失败；每条都有结果，运行脚本以 0 退出；`dEQP-VK.info.device` 记下的设备名是 Mali；内核日志干净 |
| `cts-depthclamp-mv` | 一致性测试 `dEQP-VK.draw.{renderpass, dynamic_rendering.primary_cmd_buff}.depth_clamp.{d32_sfloat, d32_sfloat_s8_uint}_clamp_four_viewports` 共 4 条，清单前加 `dEQP-VK.info.device`；设 `VK_LOADER_DRIVERS_SELECT=*panfrost*` 只装本驱动 | 4 条都是 `Pass`，没有 `Fail`、`Crash` 与其余硬失败；每条都有结果，运行脚本以 0 退出；`dEQP-VK.info.device` 记下的设备名是 Mali；`CTS-DRVLOG` 一行里 `depthstore=0`（没有片元深度写不认形态的日志）；内核日志干净。`NotSupported` 只记录 |

- 用例：`dEQP-VK.draw.<组>.shader_viewport_index.*`，组是 `renderpass` 与 `dynamic_rendering` 下的 `primary_cmd_buff`、`partial_secondary_cmd_buff`、`complete_secondary_cmd_buff`，每组 `vertex_shader_`、`fragment_shader_`、`tessellation_shader_` 各 1～16 与 `fragment_shader_implicit`，4 × 49 = 196 条，其中细分 64 条；`dEQP-VK.dynamic_state.<建法>.vp_state.*`，建法是 `monolithic`、`fast_linked_library`、`pipeline_library` 与四种 `shader_object_*`，每种 `viewport`、`viewport_array`、`scissor` 与三者的 `_mesh`，7 × 6 = 42 条。名字与 vulkan-cts-1.4.4.2 的 mustpass 清单逐条相同 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/mustpass/main/vk-default/draw.txt] [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/mustpass/main/vk-default/dynamic-state.txt]。
- 清单由判据文件里的步骤生成，写进开发板的临时目录：上传件只能取电脑上的探针产物目录，那里是构建产物、不入库，不放清单文件。
- 运行时长按条数估：每条按 3 秒计（建管线、绘制与读回，未在开发板上计时），238 条依次运行约 12 分钟，步骤限时 1800 秒。`CTS-ELAPSED` 一行记整次运行的秒数，`results.csv` 第三列是每条的秒数。
- 驱动日志：PanVK 的 `mesa_loge` 写到 `deqp-vk.exe` 的标准错误，运行脚本 `tools/cts/run-deqp-vk.ps1` 把各批的标准错误写进工作目录 `logs\` 下的 `.err`。步骤读完这些文件后写一行 `CTS-DRVLOG files=<读过的文件数> notdominated=<命中的行数>`，命中的前 5 行原样写出。
- `raster` 只判"用例"表的 10 项：`-raster` 其余 15 项归层号与视图号、裁剪与剔除、线框与点、采样位置几个模块。`vkgeom` 只编 ARM64 与 x64，不在 x86 上运行；它不在驱动包里，运行前从电脑的探针产物目录传到开发板。
- `raster-nogs` 判的是开关把多视口三项能力一起关掉、各项按缺的能力跳过。没有设备报 `geometryShader` 时 `vkgeom` 取 0 号设备，能力行末尾的 `(PanVK)` 说明取到的是本驱动。


`cts-depthclamp-mv` 的读数行（判据按这些行原文匹配，见 `board-checks.psd1`）：

```text
CTS-PKG <C:\cts 下含 deqp-vk.exe 的目录>
CTS-LOADER VK_LOADER_DRIVERS_SELECT=*panfrost*
CTS-CASES 4 plus dEQP-VK.info.device
dEQP-VK.info.device,Pass,<秒数>
dEQP-VK.draw.renderpass.depth_clamp.d32_sfloat_clamp_four_viewports,Pass,<秒数>
dEQP-VK.draw.renderpass.depth_clamp.d32_sfloat_s8_uint_clamp_four_viewports,Pass,<秒数>
dEQP-VK.draw.dynamic_rendering.primary_cmd_buff.depth_clamp.d32_sfloat_clamp_four_viewports,Pass,<秒数>
dEQP-VK.draw.dynamic_rendering.primary_cmd_buff.depth_clamp.d32_sfloat_s8_uint_clamp_four_viewports,Pass,<秒数>
RUNNER-EXIT 0
CTS-DEVICE Mali<设备名的其余部分>
CTS-DRVLOG files=<读过的 .err 与 .out 个数> depthstore=0
CTS-COMPLETE yes
CTS-ELAPSED <秒数>
```

`depthstore` 数的是驱动日志里下面这一行的条数，判据要求为 0（有它就说明某个片元着色器的深度输出没夹，那一份的深度按并集夹）：

```text
pan: fragment shader <程序名>: a depth output store is not a single 32-bit component at offset 0 (per-sample or packed depth writes are unsupported); depth keeps the clamp range of all viewports (#<序号>)
```

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-RAST-VPORT[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_viewport_array.h`、`mesa:src/panfrost/vulkan/panvk_viewport_array.c`、`mesa:src/panfrost/vulkan/panvk_vX_shader.c`、`mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c`、`mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`、`mesa:src/panfrost/vulkan/panvk_cmd_draw.h`、`mesa:src/panfrost/vulkan/panvk_vX_physical_device.c`、`mesa:src/panfrost/vulkan/panvk_shader.h`、`mesa:src/panfrost/compiler/pan_nir_lower_viewport_index.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `cts-vpindex` | 切片 | `VK-RAST-VPORT:cts-vpindex` | — |
| `raster` | 切片 | `VK-RAST-VPORT:raster` | — |
| `raster-nogs` | 切片 | `VK-RAST-VPORT:raster-nogs` | — |
| `cts-depthclamp-mv` | 切片 | `VK-RAST-VPORT:cts-depthclamp-mv` | — |
| `cts-scissor-mv` | 切片 | `VK-RAST-VPORT:cts-scissor-mv` | — |

- `code` 取 [README.md](README.md) "代码位置"表里的源文件（不含单测），另加编译器里与 D3D11 用户态驱动共用的 `pan_nir_lower_viewport_index.c`：写视口号的程序按视口号取视口变换参数在那里做，`cts-vpindex` 是它的短复现。`panvk_vX_shader.c`、`panvk_vX_cmd_draw.c`、`panvk_vX_physical_device.c` 里也有别的模块的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，`panvk_viewport_array` 是其中一项；套件里别的单测失败时这一项同样不通过。经 `mesa/build.ps1` 运行是为了先按当前源码重编测试程序，上面"离线单测"一节直接运行的测试程序可能是旧的。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-31 | 0.0.1031.1042 | CTS `draw.*.shader_viewport_index` 48 条由 `Fail` 全部转为 `Pass`。`vkgeom -raster` 的 `raster-vport-vs1` 通过，`raster-vport-gs1` 设备丢失（计算子队列读地址 0），之后各项没有测到。`fragment_operations.scissor.multi_viewport` 16 条仍画错 |
| 2026-11-01 | 0.0.1101.9 | `fragment_operations.scissor.multi_viewport` 16 条仍画错。离线查清：这组的顶点着色器只传颜色、不写 `gl_Position`（几何着色器按常数位置发全屏四边形并写视口号），硬件顶点变体编出 0 字节，绘制入口把整次绘制跳过了，什么也没画；读回的最大差值是清屏色与前两个视口颜色之差的逐分量最大值，与逐视口裁剪框无关。跳过的判定已改为 `panvk_draw_skip_without_vs` 的"没有二进制且没有应用几何着色器才跳过"，开发板上未复验 |
| 2026-11-12 | 30.0.1112.1216 | 空交集改为片元全部丢弃、视口个数变化时重算之后：CTS `pipeline.monolithic`、`fast_linked_library`、`pipeline_library` 三组的 `extended_dynamic_state.*.2_scissors_switch_clean` 与 `2_viewports_switch_clean` 16 条，4 个进程并行与逐条单独两遍都 `Pass`（此前 `Incorrect value found in attachments`）；三组名字含 `viewport` 或 `scissor` 的 624 条 `Pass` 192、`NotSupported` 432，没有失败 |
| 2026-11-17 | 30.0.1117.130 | 三分之一抽样里 `draw.*.shader_viewport_index` 60 条与 `dynamic_state.monolithic.vp_state.viewport_array` 1 条 `Fail`（各组只有视口个数 1 的一条通过；41 条此前通过，20 条曲面细分此前不支持）。逐条单独运行时的驱动日志：`pan: vertex shader (unnamed): a viewport scale/offset load is not dominated by the viewport index (compiler output order broken); that load keeps viewport 0` 与同一句的 `gs rast`。原因：取数只认"视口号写的源先于读"，后处理在视口变换之后把视口号写挪到位置写之后并插一条 `mov`（见 design.md 的"按视口号取 scale 与 offset"）。取数改为顺着 `mov` 取值之后，离线单测 `test_cts_viewport_index_shape` 两例通过；用一致性测试的 GLSL 原文编出的顶点、域、几何三种程序走驱动的降低次序，两条视口读都换成按号取。开发板上未复验 |

## 已知限制

- 视口个数的上限是 16（`maxViewports`）。16 档的每个视口只有 16×16。视口与裁剪框重叠的那一块只有 8×16，能判的像素不多。
- 1 档只有 1 个视口、1 个实例，判的是"写视口号 0 与不写时结果相同"，测不出多视口本身的做法。
- `vkgeom -raster` 里所有视口的深度范围都设成 0～1，也没开深度夹取：多视口不同深度范围 + 深度夹取要看 `cts-depthclamp-mv` 那四条。四条里各视口的深度值都在自己视口的范围内，所以它们判的是"按所属视口号夹取、四份范围各对"；"并集夹取放过所属视口之外的深度值"这一类要另加一个探针项（读回深度，判视口 0 的 `[0, 0.25]` 把 0.5 夹成 0.25），本模块还没有这一项。
- 本项同时依赖"按视口号选视口与裁剪框"和"片元着色器按视口号丢弃"两段，判失败时分不出是哪一段错。要分开，需要另加一个裁剪框与视口一样大的用例。
- 越界项在非 PanVK 设备上只判颜色集合，判不出"实现选了哪个视口的规则"；信息行给的是图元实际落到的包围盒，不是实现内部的视口号。
- 开发板上的越界项在一次绘制发两个实例的写法下运行过：读回上下两半都是绿色，程序按"下半应为橙色"判了不通过。那次结果分不出视口号 16 的实例被丢弃，还是按 0 号视口画成了绿色。改成两次绘制之后的写法在开发板上还没有运行；驱动对 15 与 16 采用同一条下标规则（`test_index_rule_nir`）。
- `raster-vport-tes1` 在电脑上的两台设备通过，只说明程序与判据正确；驱动的分配判定要在开发板上看。
- `vkgeom -raster` 没有"视口与裁剪框不相交"的用例，也没有"同一命令缓冲里只改视口个数或只改裁剪框再画"的用例。空交集靠一致性测试的 `switch_clean` 16 条看；只改个数或只改裁剪框的重算只有离线单测 `test_viewport_dirty` 核对判定函数。
- 全部视口的框为空时，点与线图元靠硬件两面剔除不产生片元，这一条没有在开发板上单独看过。应用打开 `multiViewport` 时片元着色器的反向框是第二道判断；没打开时只有面剔除。
