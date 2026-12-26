# 着色器输出层号与视口号：测试

本文件写层号与视口号输出的用例、离线单测与验证记录。模块的做法与限制见 [README.md](README.md)。视口号输出由多视口的 10 个用例覆盖，判据见[多视口与裁剪数组的测试](../viewports/testing.md)。

## 用例

| 项 | 画什么 | 判据 |
|---|---|---|
| `raster-layer` | 4 个实例，顶点段把 `gl_InstanceIndex` 写进 `gl_Layer`，画进 4 层帧缓冲 | 每层只有本实例的三角形 |
| `raster-layer-indirect` | 同样的顶点段与管线，用 `vkCmdDrawIndirect` 画 | 与 `raster-layer` 相同 |
| `raster-layer-viewindex` | 渲染通道不打开多视图，4 层帧缓冲；几何段把 1 个三角形写进第 2 层，片元段把 `gl_ViewIndex` 写进蓝色 | 第 2 层的三角形蓝色为 0，其余三层是清屏色，见"非多视图渲染里的视图号"一节 |

- 三角形的顶点是像素坐标 `(6,20)`、`(30,20)`、`(30,44)`，颜色品红。
- 顶点段把位置沿 x 右移 `0.25 × 实例号` 的 NDC，画布 64 像素时是 8 像素（`rast_layer.vert`）。第 i 层只有右移 8i 像素的那个三角形。
- 直接绘制是 `vkCmdDraw(3, 4, 0, 0)`；间接绘制把同样的 `vertexCount=3`、`instanceCount=4` 写进间接缓冲再调 `vkCmdDrawIndirect`。

判据：4 层逐层比对。第 i 层的期望形状是顶点右移 8i 像素的三角形，三角形内是品红、其余是清屏色，边界 1 像素不判。

层号写错时读回的那一层会看到别的实例的图元，因此判不通过：

- 层号都写成 0：第 0 层叠 4 个三角形，另外 3 层是空的。
- 层号与位置不一致：三角形落在该层的错位置，或落进别的层。

## 非多视图渲染里的视图号

`raster-layer-viewindex` 画 1 个三角形，顶点是像素坐标 `(16,16)`、`(48,16)`、`(48,48)`，顶点颜色是绿（40,200,70）。

- 渲染通道是普通的单子通道，没有打开多视图；帧缓冲 4 层。
- 几何段把输入三角形原样输出，三个顶点都写 `gl_Layer = 2`（`rast_layer_vi.geom`）。
- 片元段输出"顶点颜色的红、顶点颜色的绿、0.25 × `gl_ViewIndex`"（`rast_vi_fs.frag`）。

判据：4 层逐层比对。第 2 层的三角形内是（40,200,0），其余是清屏色；第 0、1、3 层整幅是清屏色。边界 1 像素不判，颜色容差是 1。

规范规定非多视图渲染里 `gl_ViewIndex` 是 0。实现把层号当成视图号时，第 2 层的蓝色是 0.25 × 2 = 0.5，读回 128，判不通过。层号取 2 而不取 0，是因为层号 0 与视图号 0 分不开。

能力：要 `geometryShader`、`multiview`（片元段读 `gl_ViewIndex`）与 `maxFramebufferLayers` 不小于 4。缺任何一项时记 `SKIP`，原因写出三个字段的取值。程序在设备报 `multiview` 时打开这个特性，渲染通道仍然不打开多视图。

## 怎么运行

```
mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000
```

`-raster` 运行光栅化这一组 25 项，其中这三项的名字是 `raster-layer`、`raster-layer-indirect` 与 `raster-layer-viewindex`。末行的格式是 `RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"`。`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序，先运行 `vulkaninfo --summary` 确认。

## 离线单测：报出项与 SPIR-V capability

组名 `panvk_lvout`，源文件 `src/panfrost/vulkan/tests/panvk_lvout_test.c`，只编 `PAN_ARCH=10` 一份，只在 x64 主机上运行。

它覆盖四件事：

| 覆盖 | 内容 |
|---|---|
| 判定矩阵 | 五个架构（v6、v7、v9、v10、v13）× 几何着色器开关两种取值，共 10 组。判据是"只有 v10 且开关打开时三项报出项都为真"，其余 9 组三项都为假 |
| 三项同真同假 | 每组另判三项互相一致。SPIR-V 的三条 capability 各由其中一项打开，缺一项就有程序编不过 |
| 开发板真实输入 | v10 加 `RK_VK_GS` 未设（板上的组合）时三项都为真；v10 加 `RK_VK_GS=0` 时三项都为假 |
| capability 编号 | 板上日志里 `vkgeom` 顶点着色器带的是 5254，核对它等于 `SpvCapabilityShaderViewportIndexLayerEXT`；另核对 SPIR-V 1.5 的 `ShaderLayer`（69）、`ShaderViewportIndex`（70）与多视口的 `MultiViewport`（57） |

命令：

```
meson test -C mesa\build\x64 panvk_lvout
```

另一个组 `panvk_godot_spv`：把开发板上存下的全部 35 个 Godot SPIR-V 按原样转成字数组做输入，另加 CTS `clip_distance.vert_geom.1` 的顶点/几何对与 `clip_cull_distance` 纯顶点形状（都按 CTS 源码用 `glslc --target-env=vulkan1.1 -O` 编出，无 `OpName`）。片元走驱动的四段注入与 io 降低，几何走距离降低与 poly 拆段，各步 NIR 校验。它钉住三件事：Godot 同管线的片元不再触发 SSA 次序断言；无 `OpName` 的几何着色器通过 `nir_validate` 的类型断言；无 `OpName` 的剔除换算真的运行起来。命令是 `meson test -C mesa\build\x64 panvk_godot_spv`。

主机单测结果：

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-31 | —（电脑上运行） | `panvk_lvout` 为 `OK`，全表 `Ok: 64`、`Fail: 0`、`Skipped: 1`；单测自身打印 `RESULT pass (0 failure(s))`。该组不建设备、不读环境变量，只输入纯函数与两份常量表 |

## 离线单测：空顶点着色器的分层绘制

两组单测钉住"顶点着色器什么也不写、几何着色器自己生成图元"的绘制：

| 组 | 用例 | 内容 |
|---|---|---|
| `panvk_godot_spv` | `test_cts_layered_empty_vs` | CTS `geometry.layered.2d_array.64_64_4.render_to_default_layer` 的顶点与几何着色器（按 `vktGeometryLayeredRenderingTests.cpp` 写出，`glslc --target-env=vulkan1.1 -O` 编）按驱动次序编：顶点着色器的硬件变体是 0 字节、软件变体非空（开发板实测 0 与 256 字节），几何着色器四段都编得出 |
| `panvk_cmd_gs_params` | `test_draw_skip_without_vs` | `panvk_draw_skip_without_vs` 的四种组合：空顶点着色器且没有应用几何着色器才跳过；空顶点着色器加应用几何着色器（上面的真实形状）仍然画 |

命令：`meson test -C mesa\build\x64 panvk_godot_spv panvk_cmd_gs_params`。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（电脑上运行） | 两组都是 `OK` |

## 离线单测：分层帧缓冲的换算

`panvk_lvout` 同一个单测另核对三组纯函数（`src/panfrost/vulkan/tests/panvk_lvout_test.c`）：

| 用例 | 内容 |
|---|---|
| `test_tiler_desc_split` | 层数 0、1、4、6、8、9、12、16、24、256 逐个算 tiler 描述符个数与最后一个描述符的层掩码；4、6、8、12 取自 CTS `geometry.layered` 的五种图像。另判"前面的满 8 层加最后一个的掩码位数"正好等于层数。16 层的掩码必须是 `0xff`（按余数取会得 0） |
| `test_preload_fetch` | `VkImageViewType` 的七个取值逐个算预载取像素的方式：一维与一维数组只有 x，数组类型在位置之后跟层号，立方体两种按二维数组取并改描述符 |
| `test_cube_tex_as_2d_array` | 按 CTS 的立方体 36×36（1 个立方体）与立方体数组 64×64（2 个立方体）打包一个立方体维数的 v10 纹理描述符，改成二维数组后维数是二维、数组长度是 6 与 12，格式、宽高、交错、级数、采样数与载荷地址原样保留 |

命令：`meson test -C mesa\build\x64 panvk_lvout`。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（电脑上运行） | `panvk_lvout` 为 `OK`，单测自身打印 `RESULT pass (0 failure(s))` |

## 离线单测：非多视图渲染里的视图号

用例 `test_view_index_non_multiview` 在组 `panvk_nir_lower_poly` 里（`src/panfrost/vulkan/tests/panvk_nir_lower_poly_test_expand.c`），直接调 `panvk_view_index.h` 的 `panvk_nir_lower_view_index`。

- 片元着色器的输出第三个分量是 0.15 × `gl_ViewIndex`，与一致性测试 `dEQP-VK.renderpasses.dynamic_rendering.*.random.*` 的片元着色器同一个算式。它按驱动的次序降到后处理之后，在驱动调用这个函数的位置调它，再按 v10 编出二进制。
- `viewMask` 取 0 与 0xb 各一次，这是那组一致性测试里非多视图渲染与多视图渲染的两个取值。0 的那次函数报告改了程序，`load_view_index` 剩 0 条；0xb 的那次函数报告没有改，`load_view_index` 剩 1 条。
- 顶点、外壳、域、几何四个阶段各建一个读视图号的最小程序，同样核对 0 与 0xb 两个取值。

单测调的是头文件里的函数，不链接按架构编的 `panvk_vX_shader.c`：驱动里调用点的位置与传入的 `viewMask` 靠 `raster-layer-viewindex` 在开发板上看。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-11 | —（电脑上运行） | `panvk_nir_lower_poly` 为 `OK`，单测自身打印 `RESULT pass (0 failure(s))` |

## Godot 首次编译要看什么

- 先把 Godot 自己的 Vulkan 管线缓存目录 `%APPDATA%\Godot\app_userdata\<项目名>\vulkan\` 移到别处（不删）。缓存在时驱动不再编 SPIR-V，断言不出现，dump 也是空的。
- 同时设置 `MESA_SPIRV_DUMP_PATH` 与 `MESA_SHADER_CACHE_DISABLE=1`，避免只命中缓存而没有 dump。每个 `panvk_compile_shader` 会输出一行 `stage/name/source_blake3`，哈希与 dump 文件名一致（`panvk_vX_shader.c`）。
- 断言框的文字只在画面上，运行日志里没有，要用 Linkr 截图记下。
- 开发板判据：Godot 4.7.2 Forward+ 不设 `RK_VK_GS`、移走管线缓存后第一次运行，退出码 0、60 帧/秒。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-31 | 0.0.1031.1042 | Godot 首次运行两次都断言 `nir.c` 的 `Expression: end`，存下 35 个 SPIR-V；只有顶点着色器 `0xcae7ae56…` 没输出编译行，它的 `gl_PerVertex` 声明了长度为 1 的裁剪与剔除距离却只写 `Position`。另设 `NIR_SKIP=nir_opt_load_store_vectorize` 断言不变。CTS 里视口高度为 0 或负数的 6 条用例是同一个断言 |
| 2026-11-01 | 0.0.1101.9 | 回归清单 `dEQP-VK.geometry.layered` 100 条全部 `Fail`（`1d_array`、`2d_array`、`3d`、`cube`、`cube_array` 各 20 条），连 `render_to_default_layer` 也是 `Image verification failed. Got unexpected pixels.`；上一包同样全错。`geometry.varying.vertex_no_op_geometry_out_1` 也错。这些用例的顶点着色器都是空的 `main`，原因见 [README.md](README.md) 的"顶点着色器什么也不写的分层绘制" |
| 2026-11-01 | 0.0.1101.815 | `geometry.layered` 100 条剩 16 条 `Fail`：`2d_array` 与 `3d` 只错 `secondary_cmd_buffer`，0 层 `Image is valid.`、1 层起错，`secondary_cmd_buffer_inherit_framebuffer` 全过；`1d_array` 的 `readback` 与 `secondary_cmd_buffer` 都从 1 层起错；`cube`、`cube_array` 的 `readback` 颜色、深度、模板从 0 面起错，`secondary_cmd_buffer` 从 1 面起错。原因见 [README.md](README.md) 的"不知道帧缓冲层数的次级命令缓冲"与"分层帧缓冲的预载" |
| 2026-10-31 | —（电脑上离线复现） | 用板上存下的 35 个 SPIR-V 离线走 `spirv_to_nir` 与 panvk 预处理加片元注入：`0x9e1b6f26….frag`（读 `gl_FrontFacing`）在 `panvk_nir_lower_fs_polygon_facing` 里触发同一断言；启用整体替换后 35 个输入全过；未启用时同一单测在 facing 注入处触发板上同一断言 |

## 电脑上的结果

命令是 `mesa\tests\out\x64\vkgeom.exe -raster -d <n> --validate -t 10000`；驱动包一列填"电脑上的显卡驱动"，不是本项目的驱动包。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | —（电脑上的 NVIDIA 显卡驱动，api 1.4.325） | `-d 0`（`NVIDIA GeForce RTX 4070 SUPER`）：`TEST raster-layer PASS`、`TEST raster-layer-indirect PASS`；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 Intel 显卡驱动，api 1.4.323） | `-d 1`（`Intel(R) UHD Graphics 770`）：同样两项 `PASS`；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-31 | —（电脑上的 NVIDIA 与 Intel 两个显卡驱动，api 1.4.325 与 1.4.323） | `-d 0` 与 `-d 1` 各运行一次，两次都是 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`；`skip=1` 是 `raster-sloc-16`。`rast_vp_vs` 写的 `gl_ViewportIndex` 在两家驱动上都编得过，说明用例的 SPIR-V 本身没有问题 |
| 2026-10-31 | —（同上，重新运行） | `raster-layer`、`raster-layer-indirect` 与整组均保持通过：两次 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`；warning 是 OBS layer 重复加载提示 |
| 2026-11-01 | —（电脑上的 NVIDIA 显卡驱动 api 1.4.341、Intel 显卡驱动 api 1.4.323） | 次级命令缓冲与预载的改动之后重新运行：两次 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`。`vkgeom` 没有次级命令缓冲与 `LOAD_OP_LOAD` 分层附件的用例，这两处改动由 CTS `geometry.layered` 上板判 |
| 2026-11-11 | —（电脑上的 NVIDIA 显卡驱动 api 1.4.341、Intel 显卡驱动 api 1.4.323） | 加 `raster-layer-viewindex` 之后运行 `-d 0` 与 `-d 1`：两台都是 `TEST raster-layer-viewindex PASS`，`RESULT pass=24 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1` |

两台设备都报 `outputLayer yes` 与 `maxFramebufferLayers 2048`（4 层帧缓冲要 `maxFramebufferLayers` 不小于 4），因此两项都没有跳过。两次的 `skip=1` 都是 `raster-sloc-16`，与层号无关。

## 开发板上要看的项

| 看什么 | 判据 |
|---|---|
| 扩展清单里有 `VK_EXT_shader_viewport_index_layer` | 没有这一项时，顶点着色器写 `gl_ViewportIndex` 的程序在建设备资源时崩溃：日志先有 `Unsupported SPIR-V capability: SpvCapabilityShaderViewportIndexLayerEXT (5254)`，再有 `invalid stage for SpvBuiltInViewportIndex`。这时记下这两行与步骤名，不要当成 `FAIL` |
| 能力行 `outputLayer yes (maxFramebufferLayers …)` | 没报 `shaderOutputLayer`（Vulkan 1.2 的核心特性）或 `maxFramebufferLayers` 小于 4 时，两项都记 `SKIP` 并写原因 |
| `TEST raster-layer` | `PASS`：4 层各有一个右移 8i 像素的品红三角形 |
| `TEST raster-layer-indirect` | `PASS`，且与 `raster-layer` 同结论：直接绘制与间接绘制的层号处理应当一样 |
| `TEST raster-layer-viewindex` | `PASS`：第 2 层的三角形是（40,200,0）。`FAIL` 且前面的行是 `raster-layer-viewindex[2]: px(…) got 40,200,128,255 want 40,200,0,255` 时，片元着色器把层号 2 当成了视图号 |
| 驱动在分层绘制处崩溃 | 程序输出一行 `CRASH: exception …` 并退出，退出码是异常码。这时记下这一行与当时的步骤名，不要当成 `FAIL` |

## 已知限制

- 只测 4 层。层数上限（设备的 `maxFramebufferLayers`）没有用例。
- 层号只取 0～3，没有越界的用例。规范不对越界层号给定行为。
- 只测写层号，不测多视图渲染通道（multiview）与 `gl_Layer` 同用的情况。
- 视图号只测片元阶段在非多视图渲染里读到 0。多视图渲染里各视图读到的视图号、顶点与几何阶段读视图号，`vkgeom` 没有用例，由一致性测试 `dEQP-VK.renderpasses.dynamic_rendering.*.random.*` 与 `dEQP-VK.multiview.*` 上板判。
- 只测顶点段写层号。几何段写层号由 `-gs` 组的 `gs-layer` 覆盖，那一项的判据写在[几何着色器的测试](../../gs-tess-so/geometry/testing.md)。
- 离线单测只覆盖 `panvk_lvout.h` 的纯函数与两份常量表，不覆盖 `panvk_vX_physical_device.c` 的接线。单测目标不链接那个文件，接线由代码核对与上板验证。
