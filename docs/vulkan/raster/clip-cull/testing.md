# 裁剪与剔除距离的测试

本文件写三组测试：模块的离线单测（组名 `panvk_clip_cull`）、拿 CTS 真实着色器按驱动次序编译的离线单测（组名 `panvk_godot_spv` 里的距离用例），以及 `vkgeom -raster` 组里裁剪距离与剔除距离两个用例。模块的做法与限制见 [README.md](README.md)，算式见 [design.md](design.md)。

## 离线单测

组名 `panvk_clip_cull`，只在 x86_64 主机、开了单测时编。单测直接调模块里的降低与算式，不建设备、不运行命令流；片元着色器的二进制按 v10 编一遍。剔除距离的插值量与挪槽连同裁剪距离、顶点阶段的槽形一起覆盖。

运行方法：`pwsh -File mesa\build.ps1 -Arch x64 -Test -BuildDir mesa\build\x64` 会连同其他单测一起运行；单独运行用

```
mesa\build\x64\src\panfrost\vulkan\tests\panvk_clip_cull_test.exe
```

结果：末行 `RESULT pass (0 failure(s))`，退出码 0。全量 x64 测试的末行是 `Ok: 66 / Fail: 0 / Skipped: 1`，本组与其余 10 个 panvk 专项单测一起运行，结果为 `Ok: 11 / Fail: 0`。

| 用例 | 覆盖什么 |
|---|---|
| `test_mask_and_slots` | 固定槽掩码与槽号：能力的四种开关组合（只开裁剪、只开剔除、两个都开、都不开）下 `CLIP_DIST0/1`、`CULL_DIST0/1`、两个插值量槽、视口号、`VAR0` 的字节偏移，与编译器 `bi_varying_base_bytes` 的算式逐项镜像核对；多视口叠开的四种组合也各算一遍。`CULL_DIST0/1` 不进掩码时与 `VAR0` 同偏移（32 字节）的情形由"只开裁剪"一行钉住；另核对插值量槽就是槽号 28、29 |
| `test_vs_compact_to_vec4s` | 顶点阶段按真实 `gather → merge → PanVK lowering` 次序：没有距离时 NIR 逐字不变；clip 取 1、4、5、8，最终只写 `CLIP_DIST0` 起的 vec4 槽 |
| `test_vs_cull_distances` | cull-only 1、8 与 clip+cull 4+4、5+3：cull 始终落在 `CULL_DIST0/1`、值是应用写的原值（-1.5 与 2.0 交替），插值量槽里是 0/1，两组都按两端同一个字节偏移核对，clip 仍留在自己的槽；没有剔除时两种变量都不建 |
| `test_gs_clip_cull_shapes` | GS 的二维输入与输出各取 0+8、8+0、4+4、5+3：输入成为 `[顶点][vec4 槽]`，两组输出槽独立，只有 cull 输出另写插值量（插值量变量与 cull 数组同形）；I/O lowering 后逐次 `nir_validate_shader` |
| `test_fs_application_distances` | FS 自己读取距离的 0+8、8+0、4+4、5+3 与动态下标：从真实 merge 后形状出发，验证独立 vec4 输入、应用读取不加插值量转换、注入不整数组加载、注入后应用剔除输入的插值方式不变、剔除判断读两个插值量槽；另直接覆盖 compact 标量数组读取（裁剪一组） |
| `test_fs_clip_nir` | 驱动注入的两组判断：逻辑输入槽（裁剪在 `CLIP_DIST0/1`、剔除在插值量槽，不读 `CULL_DIST0/1`）、插值方式、驱动位置、两个 count sysval、8 个比较及门槛、运行时分支和 `uses_discard`；剔除判断没有导数，两个插值量槽各按偏移读两次；已有同槽输入不重复声明，最终 NIR 通过校验 |
| `test_fs_compile_counts` | 个数 0、1、4、5、7、8 与合计 8 的组合均按 v10 编译；含应用动态读取的 5+3，验证后端不再对数组类型断言 |
| `test_fs_count_gates` | 替身之前 8 道门槛都在 NIR 里（裁剪、剔除各一组；个数是运行时值，门槛编进二进制） |
| `test_fs_binary_without_clip_cull` | 能力不打开时二进制与冻结的基线路径逐字节相同；同一份还核对没有丢弃与距离输入；打开时二进制不同 |
| `test_fs_internal_shader_untouched` | 驱动内部建的片元着色器不加两组判断；应用写的同形状着色器（按片元坐标读缓冲）加判断后有丢弃、没有导数、不要求辅助线程。输入含开发板实测设备丢失的两组拷贝区域 |
| `test_fs_cull_without_helper_threads` | 不用导数、不丢弃的应用片元着色器在能力的四种开关组合下按 v10 编出来 `contains_barrier` 都为假；应用自己读距离数组的同样为假；应用自己用导数的仍为真。三点判据的算例：三个顶点内外侧的 8 种组合，在图元内部、三条边与三个顶点上各判一次，只有三个顶点都在外侧时丢弃 |

另有两组相邻单测各加一条：`panvk_passthrough_gs` 的 `test_cull_inside_slots_moved` 核对内部直通几何着色器按原样移动两个插值量槽（不再像 hk 那样剔掉 `BOUNDING_BOX0/1`）；`panvk_polygon_mode_gs` 的固定槽互不重叠检查加进这两个槽。

## CTS 着色器的离线单测

组名 `panvk_godot_spv`，与 Godot 的 35 个板上 SPIR-V 同一个程序。距离一组的输入是 CTS `clipping.user_defined` 的着色器：按 `vktClippingTests.cpp` 的 `ClipDistance::initPrograms` 原样写出 GLSL，用 `glslc --target-env=vulkan1.1 -O` 编成没有 `OpName` 的 SPIR-V，再转成字数组（`src/panfrost/vulkan/tests/godot_spv/cts_*_spv.h`）。每个着色器按驱动次序走 `spirv_to_nir`、预处理、距离降低与各阶段的后续降低，最后按 v10 编出二进制（sysval 用固定值代替）。

| 用例 | 输入 | 核对 |
|---|---|---|
| `test_cts_vert_geom_distances` | `clip_distance.vert_geom.1`（对照）、`.5`、`clip_distance_dynamic_index.vert_geom.5`、`clip_cull_distance.vert_geom.1_7`、`clip_cull_distance_dynamic_index.vert_geom.1_7` 的顶点与几何着色器 | 顶点着色器编出非空的软件变体；几何着色器走 `panvk_nir_lower_gs`（I/O 降低在它里面），四段都编得出；剔除输出的原值与插值量各在其槽 |
| `test_cts_fragment_reads_cull` | `clip_cull_distance.vert.1_7_fragmentshader_read`（顶点 + 片元）、`clip_cull_distance.vert_geom.4_4_fragmentshader_read`（顶点 + 几何 + 片元） | 顶点与几何的剔除输出：写 `CULL_DIST0/1` 的值不是 b2f32 插值量，每条都配一条写插值量槽的 b2f32；片元：应用读 `gl_CullDistance` 的那条在 `CULL_DIST0/1`、不是线性插值，驱动的剔除判断读两个插值量槽、按线性插值；各段编出二进制 |

电脑上的复现结论：

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（电脑上离线复现） | 去掉 `panvk_nir_lower_gs_io` 里的展开与折叠，`clip_distance.vert_geom.5` 的几何着色器在 poly 拆段处触发 `nir_src_is_const` 断言，与开发板上原文相同；加上后五组都编得出。换回"把 `CULL_DIST0/1` 改写成插值量"的做法，`panvk_godot_spv` 的剔除输出与片元读取检查失败（原值被换成插值量、没有插值量槽、片元剔除读取被改成线性插值），`panvk_clip_cull` 报 42 条失败 |

个数的取值按"未在开发板使用的取值都输入一遍"的要求取：0（没声明）、1、4（一个 vec4 槽的边界）、5（跨到第二个槽）、7、8（规范上限）；剔除距离按单测要求单独取 0、1、8，另加合计 8 个的分法。绘制准备填个数时取哪个阶段（几何、域、顶点着色器依次取第一个绑定了的）由纯函数 `panvk_clip_cull_count_stage` 决定，`test_count_stage` 按四种绑定组合核对：只有顶点着色器、顶点加域着色器（DXVK 把域着色器的 `SV_ClipDistance` 翻成域着色器写 `gl_ClipDistance`、顶点着色器不写，`vkgeom` 的 `tess-clip-tes-only` 同形）、顶点加域加几何着色器、顶点加几何着色器。sysval 的写入不在这里，靠代码核对与开发板看。

## 用例

| 项 | 着色器写什么 | 画什么 | 判据 |
|---|---|---|---|
| `raster-clip8` | 8 个裁剪距离：0 号取 NDC 的 x，1～7 号固定 1.0 | 铺满整幅的三角形 | 左半幅是清屏色、右半幅是绿色 |
| `raster-cull8` | 8 个剔除距离：0 号取 NDC 的 x，1～7 号固定 1.0 | 左上、右上各一个三角形 | 只剩右上那个，左上象限是清屏色 |

- 裁剪距离的着色器重声明了 `gl_PerVertex` 块，接口里只有一个 `gl_ClipDistance[8]`（`rast_clip.vert`）。不重声明时 glslc 会同时生成 `gl_CullDistance[1]`，两个数组的个数相加是 9，超过设备的 `maxCombinedClipAndCullDistances`（8）。
- 0 号裁剪距离等于 NDC 的 x，`w` 是 1，裁剪点落在 `x = 32` 这条像素边界上，没有半像素的取整歧义。
- 1～7 号都写 1.0（在内侧），用来把 8 个槽写满：数组个数是 8 时驱动要按 8 个槽降低，只写 1 个槽的着色器测不到这一段。
- 剔除距离的 0 号也等于 NDC 的 x。右上那个三角形三个顶点的 x 都在 0 的右侧（正），整块保留；左上那个都在左侧（负），整块丢弃。
- 剔除距离只丢整个图元，不按它裁剪。被丢弃的图元不会留下半块，左上象限必须是清屏色。

判据：像素坐标下 `(32,0)-(64,64)` 内是绿色，其余是清屏色，边界 1 像素不判。剔除项只把右上三角形 `(36,4)-(60,4)-(60,28)` 当形状判，左上附近必须与清屏色逐像素相同。

裁剪距离没被降低、或降成"丢弃整个图元"时，`raster-clip8` 会剩下整幅绿色或整幅清屏色；剔除距离没被降低时，`raster-cull8` 的左上半会画出红色三角形。两种情况都判不通过。

## 怎么运行

```
mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000
```

`-raster` 运行光栅化这一组 25 项，其中这两项的名字是 `raster-clip8` 与 `raster-cull8`。末行的格式是 `RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"`。`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序，先运行 `vulkaninfo --summary` 确认。

## 电脑上的结果

命令是 `mesa\tests\out\x64\vkgeom.exe -raster -d <n> --validate -t 10000`；驱动包一列填"电脑上的显卡驱动"，不是本项目的驱动包。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | —（电脑上的 NVIDIA 显卡驱动，api 1.4.325） | `-d 0`（`NVIDIA GeForce RTX 4070 SUPER`）：`TEST raster-clip8 PASS`、`TEST raster-cull8 PASS`；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 Intel 显卡驱动，api 1.4.323） | `-d 1`（`Intel(R) UHD Graphics 770`）：同样两项 `PASS`；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-31 | —（电脑上的 NVIDIA 与 Intel 显卡驱动） | 重新运行 `-d 0` 与 `-d 1`，`raster-clip8`、`raster-cull8` 均 `PASS`；两次都是 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`。warning 是同一个 OBS layer 重复加载提示 |

两台设备都报 `clipDistance yes (max 8)` 与 `cullDistance yes (max 8)`，因此两项都没有跳过。加校验层后 `maxCombinedClipAndCullDistances` 这一项也不再报错（着色器接口里只剩一个距离数组）。两次的 `skip=1` 都是 `raster-sloc-16`，与裁剪剔除无关。

## 开发板上要看的项

| 看什么 | 判据 |
|---|---|
| 能力行 `clipDistance yes (max 8), cullDistance yes (max 8)` | 缺 `shaderClipDistance` 或 `maxClipDistances` 小于 8 时 `raster-clip8` 记 `SKIP`；缺 `shaderCullDistance` 或 `maxCullDistances` 小于 8 时 `raster-cull8` 记 `SKIP`，原因写在同一行并带取值 |
| `TEST raster-clip8` | `PASS`：右半幅绿色、左半幅清屏色 |
| `TEST raster-cull8` | `PASS`：右上半的三角形在，左上半整块清屏色 |

## 开发板切片

上面两张表里的两项与 CTS 的两处取证各有切片（`board-checks.psd1`，第 2 版按切片组织，切片名是 `VK-RAST-CLIP:<切片名>`）。三片都离屏绘制，屏幕上不画任何内容。

| 切片 | 做什么 | 会话 | 预算 | 判据 |
|---|---|---|---|---|
| `vkgeom-raster` | `vkgeom.exe -raster` 整组 25 项，只判本模块的两项 | `service` | 60 s | `TEST raster-clip8 PASS`、`TEST raster-cull8 PASS`；没有结构化 `ERR` 行；内核日志干净（没有 `E` 级行、没有页错误与超时恢复） |
| `cts-user-defined` | 板上 CTS 包里的 `dEQP-VK.clipping.user_defined` 整组，逐行字面清单 | `service` | 1200 s | 见下面的清单判据 |
| `cts-clip-volume` | 板上 CTS 包里的 `dEQP-VK.clipping.clip_volume` 整组（邻接图元与点列表） | `service` | 400 s | 同上 |

- `vkgeom-raster` 是模块自己的两项：此前那一轮的设备丢失把它挡住过，两项一直没有读数。能力行（`clipDistance yes (max 8), cullDistance yes (max 8)`）只记录：缺能力位时两项自己记 `SKIP`，切片判 `SKIP`，不判 `FAIL`。
- 两片 CTS 的用例表按板上 `C:\cts` 下含 `deqp-vk.exe` 的最新目录里的 `vk-default.txt` 生成：按行原样写进批次（`tools\cts\run-deqp-vk.ps1` 始终传 `--deqp-case-list-file`，通配不展开），组名分别是 `^dEQP-VK\.clipping\.user_defined\.` 与 `^dEQP-VK\.clipping\.clip_volume\.`。整批交给 `run-deqp-vk.ps1 -Jobs 4 -BatchSize 50 -TestTimeoutSec 180`。
- 判据（`From` 都是那一步的程序输出）：`CTS-PKG <目录>` 记包位置；`CTS-CASES <n>` 为正整数（为 0 说明组名与这个 CTS 包对不上）；`RUNNER-EXIT 0`；`CTS-COMPLETE yes`（`results.csv` 行数等于清单条数）；`CTS-SUMMARY rows=<n> Pass=<n> …` 里 `Pass` 不少于 1；`dEQP-VK.clipping.…,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),` 一行都没有：设备丢失记成 `DeviceLost`，崩溃记成 `Crash`，画错记成 `Fail`——这三类正是此前 `clip_volume` 与 `user_defined` 两组出过的。`NotSupported` 与两种 warning 只记录，逐条留在证据里。
- `CTS-ELAPSED <秒>` 与 `CASE <用例名>` 只记录：前者是下一次重写 `Seconds` 的依据，后者说明这一次跑了哪些用例。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-31 | 0.0.1031.1042 | CTS `clipping.user_defined`：`clip_distance` 两组的纯顶点组合 32 条全部 `Pass`；四组的 `vert_geom` 64 条仍崩，断言是 `nir_validate` 的 `glsl_type_is_scalar`；`clip_cull_distance` 两组的纯顶点组合 28 条画错。`clipping.clip_volume` 带邻接图元与点列表的 17 条设备丢失。`vkgeom -raster` 被前面的设备丢失挡住，`raster-clip8`、`raster-cull8` 没有测到 |
| 2026-11-01 | 0.0.1101.9 | `vert_geom` 只剩 44 条崩溃，断言换成 `nir_src_is_const`：全是距离数组占两个 vec4 槽的组合（裁剪 5～8、裁剪加剔除跨槽），裁剪 1～4 与 4+4 都 `Pass`。片元读剔除距离的 16 条画错（纯顶点 1_7～7_1 两组各 7 条、两组 `vert_geom.4_4_fragmentshader_read`），只读裁剪距离的同名用例都 `Pass`；`clip_cull_distance` 不读距离的纯顶点组合全部 `Pass` |

## 已知限制

- 板上用例只测 8 个距离。0 个与 1 个距离的用例由驱动的离线单测覆盖，本程序不覆盖。
- 裁剪距离只有 0 号按位置算，1～7 号都是常数 1.0。多个裁剪平面同时起作用（相交）没有用例。
- 剔除距离也只用 0 号按位置算。1～7 号的常数 1.0 对图元恒为正，测的是"没用的槽不影响结果"。
- 没有"裁剪距离与剔除距离同在一个着色器里"的用例：两者同时写时接口里的个数相加不能超过设备的 `maxCombinedClipAndCullDistances`（本机是 8），8 加 8 在多数设备上编不过。
- 被裁剪的一侧只判颜色是清屏色，不判裁剪边上顶点属性的插值对不对。
- 应用几何着色器的二维输入、独立输出槽和 I/O lowering 已由 `test_gs_clip_cull_shapes` 与 `test_cts_vert_geom_distances` 覆盖；这只证明 NIR 形状与后端编译，不替代板上 `dEQP-VK.clipping.user_defined` 的崩溃项和图像比对。
- 片元读剔除距离的值对不对（CTS 期望 ±0.5 的线性插值）只能上板看：离线单测核对的是读取的槽与插值方式、写进槽的是不是原值，不运行着色器。
