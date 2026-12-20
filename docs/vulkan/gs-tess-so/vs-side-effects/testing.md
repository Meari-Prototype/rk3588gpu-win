# 有副作用的顶点着色器的测试

本文件写测试程序 `vkgeom` 的 `-sidefx` 组：5 个用例画什么、判据怎么算、电脑上的结果、开发板上要看哪几行、哪些情况没覆盖。程序骨架、离屏画布与逐像素判定的做法见[几何着色器模拟的测试](../geometry/testing.md)。

- 文档号：`VK-GTS-VSSE`。

## 用例

| 项 | 画什么 | 判据 |
|---|---|---|
| `sidefx-vs-atomic` | 非索引绘制 6 个顶点（两个三角形）、3 个实例；顶点段每次调用把原子计数加 1 | 计数等于 18，即顶点数 × 实例数，按精确值判 |
| `sidefx-vs-indexed` | 带索引 `UINT16`：12 个索引、6 个不同的索引、3 个实例 | 计数在 6～36：不少于不同索引的个数，不多于索引数 × 实例数 |
| `sidefx-vs-store` | 同一画面、2 个实例；顶点段写 `store[gl_VertexIndex] = gl_VertexIndex * 3 + 1` | 槽 0～5 等于算式的结果；槽 6～4095 仍是程序填的哨兵值 |
| `sidefx-gs-store` | 4 个输入三角形（四个象限各一个）、1 个实例；几何段写 `store[gl_PrimitiveIDIn] = gl_PrimitiveIDIn * 7 + 3`，并把输入三角形原样发出 | 槽 0～3 等于算式的结果；四个象限的像素仍然比对 |
| `sidefx-gs-atomic` | 同一画面；几何段每次调用把原子计数加 1 | 计数不少于 4（输入图元数），不大于 1048576 |

每项同时逐像素比对读回图，与其它组用同一套判定：形状内是图元颜色，形状外是清屏色，边界 1 像素不判。图元都在画面内，画面比对用来确认管线确实执行了；判本组的是存储缓冲里的两项结果。

着色器共用的两个存储缓冲：0 号是 4096 个 `uint32` 的槽数组，1 号是一个 `uint32` 的原子计数。每项开始前把槽填成哨兵值 `0xDEADBEEF`、计数清零。

## 判据怎么算

- 非索引绘制按精确值判：每个顶点的号唯一，实现没有合并调用的余地。
- 带索引只判范围：规范允许实现按索引逐个调用，也允许只对每个不同的索引调用一次。电脑上的两台设备都是后者：12 个索引 × 3 个实例是 36，实际计数是 6 × 3 = 18。
- 几何段只判下界：实现可以多执行调用，例如越界挡线程、空图元、位置段与 varying 段各执行一遍。多执行的调用写到的槽不判，因为图元号可能超出输入图元的个数。
- 存储的值由着色器算式决定，程序里有一份同式的 C 函数 `sfx_vs_value`、`sfx_gs_value`，着色器里是 `id * 3u + 1u` 与 `n * 7u + 3u`。两边算错一处，判定就对不上。
- 值只由顶点号（图元号）决定，不含调用次序。同一个槽被写多次也只有一个取值；实现若把"第几次调用"当值写进去，第二个实例写出的值就与第一个不同，判定不通过。
- 顶点段用 2 个实例写同一批槽：写两遍的值必须相同，这一条同样判"值不含调用次序"。

## 顶点段的实例号必须进着色器

在 NVIDIA GeForce RTX 4070 SUPER 上，顶点段不读实例号时，6 个顶点 3 个实例只执行 6 次顶点调用，原子计数是 6 而不是 18；Intel UHD Graphics 770 上同样的着色器是 18，因此这一条只在 NVIDIA 上表现出来。

顶点段因此把实例号折进位置的亚像素偏移（1e-6 NDC，约 3e-5 像素）。实例号进了着色器，驱动就不能把几个实例的调用合并成一次；偏移远小于 1 像素，画面判定与实例数无关。把实例号折进去之后两台设备都是 18。

## 在电脑上运行

1. 编 x64 版，同时运行校验层：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate -Src mesa\src\mesa-26.0.8
   ```

   结果：`BUILD-TESTS PASS arch=x64 programs=14 warnings=0 machine=X64`；`vkgeom.exe --validate -t 10000` 一行是 `exit 0 与 VALIDATION errors=0 warnings=1`。那 1 条 warning 是系统的 OBS 层清单重复，其它几个 Vulkan 程序也有。

2. 编 ARM64 版：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch arm64 -Src mesa\src\mesa-26.0.8
   ```

   结果：`BUILD-TESTS PASS arch=arm64 programs=14 warnings=0 machine=ARM64`。

3. 两台设备各执行一次：

   ```
   mesa\tests\out\x64\vkgeom.exe -sidefx --validate -d 0 -t 10000
   mesa\tests\out\x64\vkgeom.exe -sidefx --validate -d 1 -t 10000
   ```

   结果：两次都是 5 项 `PASS`、`VALIDATION errors=0`、`RESULT pass=5 fail=0 skip=0 exit=0`。

> 注意：`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序。程序启动时先打印每台设备的 `geometryShader` 与 `vertexPipelineStoresAndAtomics`。

## 电脑上的结果

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | —（电脑上的 NVIDIA 显卡驱动，api 1.4.325） | `-d 0`（`NVIDIA GeForce RTX 4070 SUPER`）：5 项全 `PASS`；`RESULT pass=5 fail=0 skip=0 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 Intel 显卡驱动，api 1.4.323） | `-d 1`（`Intel(R) UHD Graphics 770`）：5 项全 `PASS`；`RESULT pass=5 fail=0 skip=0 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 NVIDIA 与 Intel 显卡驱动） | 全部组一起运行：两台都是 `RESULT pass=52 fail=0 skip=1 exit=0`。跳过的 1 项是 `raster-sloc-16`，与侧作用无关 |
| 2026-10-29 | 未上板：电脑上的 NVIDIA 与 Intel 两台设备，顶点段不读实例号时 | `-d 0` 的 `sidefx-vs-atomic` 不通过：计数 6、应为 18。`-d 1` 是 18，通过。这一条决定顶点段要读实例号 |

## 开发板上要看的项

| 看什么 | 判据 |
|---|---|
| 能力行 `side effects: vertexPipelineStoresAndAtomics yes, geometryShader yes` | 报 `vertexPipelineStoresAndAtomics` 为 `no` 时 5 项都 `SKIP`；只报 `geometryShader` 为 `no` 时只有两项几何段的用例 `SKIP`。两种都写出字段名与取值 |
| `TEST sidefx-vs-atomic` | `PASS`，计数 18。PanVK 的顶点段是计算路径上的软件变体，每个顶点每个实例执行一次 |
| `TEST sidefx-vs-indexed` | `PASS`，日志行 `sidefx-vs-indexed: counter <n> in 6..36` 里的 `n` 落在范围里。PanVK 只对不同的索引调用一次时是 18 |
| `TEST sidefx-vs-store` | `PASS`：槽 0～5 是 1、4、7、10、13、16，槽 6 以后仍是 `0xDEADBEEF`。这一项判软件顶点段取的槽号 |
| `TEST sidefx-gs-store` | `PASS`，日志行 `sidefx-gs-store: store[0..3] = 0x00000003 0x0000000a 0x00000011 0x00000018`，即 3、10、17、24 |
| `TEST sidefx-gs-atomic` | `PASS`。日志行的计数比 4 大说明几何段多执行了调用（例如位置段与 varying 段各一遍时是 8），按"不少于"判 |
| 设 `RK_VK_GS=0` 再运行 `vkgeom.exe -sidefx` | 5 项都 `SKIP`，原因写 `vertexPipelineStoresAndAtomics=false` 或 `geometryShader=false` 与取值 |
| 内核日志 | 没有页错误、没有超时恢复 |

## 离线单测

单测 `panvk_vs_sidefx` 在电脑上运行，只编 `PAN_ARCH=10` 一份，不建设备。它输入的是 GLSL 编好的 SPIR-V，放在 `src/panfrost/vulkan/tests/poly_shaders/` 下，与 `vkgeom` 的顶点段同一份源码：`vs_sidefx_vkgeom.vert` 与 `mesa/tests/vkgeom/sidefx_vs.vert` 逐字节相同。

| 用例 | 输入 | 判据 |
|---|---|---|
| 真实输入的"写内存"位 | 只写存储、只做原子且用返回值、写存储图像、`vkgeom` 顶点段原样副本、开发板 np1 / np4 的显式声明形态、开发板 np3 的多视图形态、开发板多视图写位置的 v1 形态、`sw_vs.vert` 的软件顶点着色器 | 前七个为真，最后一个为假 |
| 编译条件 | 能力位与"写内存"位的四种组合 | 两个都真时才多编软件变体 |
| 绘制选路与逐视图 | 能力位 ×"写内存"位四种组合；视图掩码 0x1、0x3（开发板实测的两种渲染通道）、0xa、0xff | 两位都真才绑直通几何着色器，与 [design.md](design.md) 的选路表一致。绑了几何着色器的多视图绘制拆成每个视图一遍：每一遍的 `view_mask` 只有一位，视图号是这一位的位号，各遍合起来是渲染通道的掩码；3 个顶点的绘制每个视图派发 3 次顶点调用。没有几何链的多视图绘制与非多视图绘制不拆 |
| 软件变体编得出来 | 七个写内存的着色器 | 各按驱动次序编出一份非空二进制；两个多视图的按视图掩码 0x3 的管线编 |
| 能力不打开时不变 | 八个输入 | 硬件变体与"冻结的起点"那份镜像编出的逐字节相同；能力不打开时不多编软件变体 |
| 多视图里副作用按视图、按顶点各执行一次 | 开发板 np3 的着色器（`gl_ViewIndex` 计数、不写位置）与 v1 的着色器（同样计数、写位置），视图掩码 0x3 | 写内存为真；写不写位置都绑直通几何着色器，绘制拆成两遍；每一遍的派发网格是（3，1，1），没有投机执行多出来的顶点；硬件变体做按视图的循环、软件变体不做；软件变体里只有一份原子、不在循环里，`gl_ViewIndex` 换成一次读 sysval，没有留给后端的 `load_view_index` |
| 子组一项的条件 | 阶段位 × 用没用子组运算的四种组合 | 两个都真时才为真 |
| 与写内存一项合成 | 能力位、写内存、阶段位、子组运算四个输入的十六种组合 | 选路是两项之"或"；顶点与域两个阶段编译时多编软件变体、绘制时绑直通几何着色器都跟着这个结果；绑了直通几何着色器的组合一定编了软件变体 |
| 子组运算的 NIR 判断，手工构造 | `reduce`、`ballot`、`read_first_invocation`、`load_subgroup_invocation`、`load_subgroup_eq_mask`、系统值变量形态的通道号；`load_subgroup_size`、系统值变量形态的子组大小、没有子组运算 | 前六个为真，后三个为假 |
| 子组运算的 NIR 判断，SPIR-V 输入 | glslangValidator 编的 `subgroupAdd(gl_VertexIndex)`（`poly_shaders/vs_lane_ops.vert`）；用例一的八个真实输入 | 前者在 `spirv_to_nir` 之后与 `nir_lower_system_values` 之后都为真；八个真实输入都没有子组运算，为假，变体个数与二进制因此不变 |

`np1` / `np4`、`np3` 与 v1 的着色器是开发板上一致性测试记录里 `ShaderSource` 的原样副本，放在 `poly_shaders/vs_sidefx_nopos_explicit.vert`、`vs_sidefx_nopos_multiview.vert` 与 `vs_sidefx_pos_multiview.vert`。按视图的重复由绘制拆成每个视图一遍给出，拆法、每一遍的视图掩码与视图号、哪个变体做按视图的循环都是 `panvk_view_index.h` 里的纯函数，单测直接调用。单测目标不链接 `panvk_vX_shader.c` 与 `csf/panvk_vX_cmd_draw.c`：测试里按驱动次序对软件变体做同样的几步，再数着色器里的原子、它所在的循环与视图号的读法；每一遍确实发出派发链与 rast 段，要在开发板上判。

直通几何着色器的补位置另有一条单测 `panvk_passthrough_gs`：键的输出位里没有位置时，`outputs_written` 加上位置位、`inputs_read` 不加，三个输出顶点各写一个来源为 NaN 的位置；走 poly 的降低之后 rast 段写位置、来源里仍有 NaN，图元因此不产生。

"写内存"这一位由 `spirv_to_nir` 之后的 `nir_shader_gather_info` 收集，与驱动在 `panvk_lower_nir` 末尾做的是同一次收集。存储缓冲与图像的降低按驱动的次序做，只把描述符换成常数地址。单测不关心运行时地址，只关心后端收到的指令形状。

最后一行比的是单测里的两份镜像：`vs_compile` 与 `vs_compile_baseline`。两份一字不差时这条恒为真，它挡的是以后往顶点路径加降低步骤时只改一边。单测目标不链接 `panvk_vX_shader.c`（`meson.build` 只编 `panvk_nir_lower_poly.c`、`panvk_nir_lower_gs.c` 与测试文件），因此驱动那一侧的"能力不打开时硬件变体不变"不能靠它证明。

驱动那一侧的依据是顶点路径没有为这套机制新增降低步骤：`panvk_compile_shader` 的顶点一支只多了一次 `nir_shader_gather_info` 与一个布尔判断。多视图渲染通道里硬件变体另有一次 `nir_lower_returns`，它在 `view_mask` 非零时都做，与能力位无关（见 [design.md](design.md#多视图渲染通道)）。非多视图绘制的硬件变体编译次序因此与没有这套机制时逐条相同。

运行：

```
meson test -C <构建目录> panvk_vs_sidefx
```

结果：`RESULT pass (0 failure(s))`，在 64 项里 `OK`。

## 不写位置的顶点着色器

开发板 `vk-default` 第 2 份里 `dEQP-VK.pipeline.{monolithic,pipeline_library,fast_linked_library}.no_position.*` 有 97 条不通过，按结果原文分三类。判据见 VK-GL-CTS 的 `vktPipelineNoPositionTests.cpp`：片元着色器恒写清屏色 `(0,0,1,1)`，整幅必须等于清屏色；每个视图的计数期望 3（`expectedCounters` 的顶点段是 3），判据接受等于 3 或 3 的整数倍 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/pipeline/vktPipelineNoPositionTests.cpp:1005-1085]。

| 类 | 条数 | 原文 | 原因 | 处理 |
|---|---|---|---|---|
| 帧缓冲不是清屏色 | 86 | `Unexpected color found at pixel (0, 0) in layer 0` | 一个图元都没覆盖，没有 tile 写回，清屏色没落到内存 | 不写位置时不发 rast，改发一次全屏屏障绘制（`csf/panvk_vX_cmd_draw.c`） |
| 计数多一次 | 10 | `Unexpected SSBO counter value in view 0 for the vertex shader: got 4 but expected 3` | 硬件为 3 个顶点的绘制发起了 4 次顶点着色 | 多视图里写内存的顶点着色器走计算路径，绘制每个视图发一遍（`panvk_view_index.h`、`csf/panvk_vX_cmd_draw.c` 的 `draw_per_view`）。写位置的 8 条（`.ssbo_writes.{multiview,device_index_as_view_index}.v1`）是同一原文、同一处理 |
| 设备丢失 | 1 | `VK_ERROR_DEVICE_LOST`，内核日志 `CS_FAULT ... exception 0x58`（`DATA_INVALID_FAULT`） | rast 段没有位置可写，位置 FIFO 里没有合法写；np1 与 np4 是直接绘制 | 直接绘制在 `panvk_cmd_draw` 里直接返回、不发 rast（`csf/panvk_vX_cmd_draw.c`）；间接绘制仍发 rast，由直通几何着色器补 NaN 位置（`panvk_passthrough_gs.c`） |

开发板上要看：

| 看什么 | 判据 |
|---|---|
| `caselists/vk-gts-t22-nopos-ssbo.txt` 的 97 条 | 全部通过：帧缓冲是清屏色、每个视图的计数是 3、没有设备丢失 |
| 其中 `.ssbo_writes.{multiview,device_index_as_view_index}.v1` 的 8 条 | 通过。计数仍是 4 时软件变体没有接上；计数对而画面不对时，看每一遍的 `view_mask` 是否只画进了自己的层 |
| 同组已经通过的 `.no_position.` 行 | 不退步 |
| 内核日志 | 没有 `CS_FAULT` |

## 已知限制

- 程序只测存储缓冲与原子，没有图像写的用例。图像写的路径只有离线单测的 `vs_sidefx_image.vert` 覆盖，判的是驱动编得出软件变体，不判写到哪里。
- 原子的返回值没有用上：只判副作用，不判 `atomicAdd` 的返回值。
- 带索引只用 `UINT16`。`UINT8` 与 `UINT32` 索引没有侧作用的用例。
- `firstVertex` 与 `vertexOffset` 都取 0。槽号取 `gl_VertexIndex`，驱动漏加偏移时本组测不到。
- 槽只有 4096 个。顶点号超出这个范围的调用不写、不判。
- 几何段两项都只画 1 个实例。几何段的顶点段是 `geom_vs`，它按实例号把位置沿 x 错开 16 像素，多个实例互相盖住，四个象限的画面就对不上。
- 只有一组描述符（2 个 binding）。多个描述符集、推常量、多个存储缓冲都没有用例。
- 不测多视图渲染通道里顶点段写存储。驱动把这种绘制每个视图发一遍；本组没有覆盖，由一致性测试的 `no_position` 组覆盖。
- 不测用了子组运算的顶点与域着色器的实际绘制。编译条件与选路由离线单测覆盖；D3D12 一侧的探针 `-sm6` 有顶点、域、几何三项波操作（见[着色器模型 6.x 编译缺口的测试](../../../umd-common/shader-compiler/sm6-gaps/testing.md)）。
- 不测域着色器写内存。`-sidefx` 组只有顶点段与几何段；域着色器写内存的编译条件与选路由离线单测的 `panvk_tess_sw_variant_needed` 表覆盖（`panvk_nir_lower_poly_test`），实际绘制没有用例。间接细分的这一类绘制被丢弃，也没有用例。
- 图元全在画面内，因此不判"被裁剪或剔除的顶点是否仍执行顶点段"。
