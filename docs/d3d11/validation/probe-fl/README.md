---
id: D11-VAL-PFL
title: 格式、上报与可选能力的探针
paths:
  - mesa/tests/fl11probe/fl11probe_fl.h
  - mesa/tests/fl11probe/fl11probe_f111.h
  - mesa/tests/fl11probe/fl11probe_opt.h
  - mesa/tests/fl11probe/fl11probe_tile.h
  - mesa/tests/fl11probe/fl11probe_thrd.h
  - mesa/tests/fl11probe/fl11probe.c
  - mesa/tests/build-tests.ps1
---
# 格式、上报与可选能力的探针

fl11probe 的 `-rep` 子命令核对功能等级上报，`-fmt` 子命令核对 BC6H、BC7 与 16 位格式的解码与渲染，`-f111` 子命令核对各阶段的 UAV、64 个可读写资源槽、强制采样数、只绑 UAV 的绘制与 `ClearView`，`-opt` 子命令核对可选能力字段、默认资源的映射、模板参考值、有类型 UAV 读、多视口与分层渲染，`-tile` 子命令核对平铺资源的块形状、映射、复制、映射复制、别名、池大小调整、mip 生成、多重采样解析、绘制与 UAV 写入、资源屏障，`-thrd` 子命令核对并发创建、延迟上下文与命令列表的能力、绘制、状态恢复、映射、嵌套、查询、回收与多线程录制。`-rep` 按等级列表建设备，核对运行时给的等级，并把应用经 `CheckFeatureSupport` 读到的能力结构原样打印；`-fmt`、`-f111`、`-opt`、`-tile` 与 `-thrd` 在两边建同一份资源，读回后比对。

## 职责

- 负责：fl11probe 的 `-rep` 两项子测试 `rep_levels` 与 `rep_options`，见本文的"-rep 的两项子测试"。
- 负责：fl11probe 的 `-fmt` 五项子测试 `fmt_bptc`、`fmt_16bpp`、`fmt_16bpp_rt565`、`fmt_16bpp_rt5551`、`fmt_16bpp_rt4444`，见本文的"-fmt 的五项子测试"。
- 负责：fl11probe 的 `-f111` 第一组十项子测试 `uavs_vs`、`uavs_gs`、`uavs_gs_ret`、`uavs_gs_ret_idx`、`uavs_gs_ret_ind`、`uavs_vs_ps`、`uavs_vs_indirect`、`uav64_cs`、`uav64_om`、`uav64_counter`，见本文的"-f111 的第一组十项子测试"。
- 负责：fl11probe 的 `-f111` 第二组四项子测试 `tir_cov`、`uavonly_fsc`、`fsc1_msaa`、`clearview`，见本文的"-f111 的第二组四项子测试"。
- 负责：fl11probe 的 `-opt` 前六项子测试 `opt_caps`、`opt_map_buf`、`opt_map_tex`、`opt_sref`、`opt_tuav_set`、`opt_tuav_opt`，见本文的"-opt 的二十四项子测试"。
- 负责：fl11probe 的 `-opt` 后十八项子测试 `opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_vp16`、`opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube`、`opt_vprt_vs`、`opt_vprt_ds`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread`、`opt_clip_tess_cp`、`opt_clip_psread1`、`opt_clip_ps_partial`、`opt_clip_gs_read`、`opt_vp_unset`：单视口写视口号、像素着色器读层号、裁剪距离、16 个视口与裁剪框、分层渲染、增量渲染压力批、任意阶段写下标、域着色器不写视口号、越界下标、剔除距离、像素着色器读两个寄存器的裁剪距离、裁剪距离经外壳控制点传给域着色器、像素着色器只读第二个裁剪寄存器、像素着色器的输入签名只含第二个裁剪寄存器、几何着色器读上游的裁剪距离与没设过的视口，共二十四项，见同一节。
- 负责：fl11probe 的 `-tile` 前五项子测试 `tile_caps`、`tile_map_tex2d`、`tile_map_buf`、`tile_copy_tiles`、`tile_copy_mappings`：平铺档与块形状、平铺纹理与缓冲的映射、双向 `CopyTiles`、`CopyTileMappings`，见本文的"-tile 的十一项子测试"。
- 负责：fl11probe 的 `-tile` 后六项子测试 `tile_alias`、`tile_resize`、`tile_mips`、`tile_msaa4x`、`tile_rt_uav`、`tile_barrier`：一块池块的多处别名与 `REUSE_SINGLE_TILE`、池的增长与缩小、带打包 mip 的 `GenerateMips`、4 个采样的平铺渲染目标、绘制与 UAV 写入同一资源、`TiledResourceBarrier`，见同一节。
- 负责：fl11probe 的 `-thrd` 十二项子测试 `thrd_caps`、`thrd_dc_draw`、`thrd_dc_restore`、`thrd_dc_inherit`、`thrd_dc_map`、`thrd_dc_update_box`、`thrd_dc_nested`、`thrd_dc_query`、`thrd_dc_reuse`、`thrd_dc_threads`、`thrd_create_mt`、`thrd_destroy_mt`：线程能力的两个字段、延迟上下文的绘制与状态恢复、命令列表不继承立即上下文状态、动态常量缓冲的两次丢弃与追加、带目的框的更新、嵌套执行、遮挡查询、列表重用、多线程录制、并发创建与并发释放，见本文的"-thrd 的十二项子测试"。
- 负责：把功能等级上报与可选能力的实际取值打出来，并把 BC6H、BC7、16 位格式的解码值与渲染结果、各阶段 UAV 的写入、覆盖位与 `ClearView` 的结果、平铺资源的块形状与读回结果读回比对。判据只落在两边能定论的部分，其余只打印。
- 依赖：`D11-VAL-PFW`（[探针公共框架与 WARP 比对](../probe-framework/README.md)）。子测试建在它的公共函数上：`device_created` 建被测与参照设备、`test_pass`/`test_fail`/`test_skip` 打判据行、`fl_str` 把等级写成 `11_1` 这样的字符串、`compile_hlsl` 编着色器、`run_both` 两边各运行一遍并读回、`cmp_bytes_tol` 与 `cmp_tex_rows` 比对。
- 依赖：`D11-FL`（[功能等级上报与格式](../../feature-level/README.md)）与 `D11-OPT`（[可选能力](../../optional/README.md)）。被测的上报、格式翻译与能力问答先要实现，判据才有意义。
- 不负责：探针框架本身（参数、适配器选择、设备创建、`TEST`/`RESULT` 行格式、看门狗），见[探针公共框架与 WARP 比对](../probe-framework/README.md)。
- 不负责：`CheckFormatSupport` 的格式能力位逐位核对（归[新格式](../../feature-level/formats/README.md)的单元测试与 `rep_formats`）。
- 不负责：强制采样数与 `ClearView` 在驱动里的实现，归[功能等级 11_1 的加载](../../../d3d-umd/loading/d3d11-1/README.md)与[与目标无关的光栅化](../../fl11-1/tir/README.md)；本文只核对两边的结果。

## 用法

```
fl11probe -rep [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
fl11probe -fmt [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
fl11probe -f111 [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
fl11probe -opt [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
fl11probe -tile [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
fl11probe -thrd [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
```

- 给了 `-rep`、`-fmt`、`-f111`、`-opt`、`-tile` 或 `-thrd` 时框架的三项 smoke 不运行，改为运行 `compare_selfcheck`（比较函数自检，不用设备）、`device_created` 与所给子命令的子测试。
- `-opt` 不带 `-fl` 时请求 11_1：可选能力按 11.1 的接口档查询。`-tile` 按 `-fl` 的缺省值 11_0；平铺资源从 11_0 起可用，`-opt` 与 `-tile` 同时给出而没写 `-fl` 时按 `-opt` 的 11_1。
- `-only <名>[,<名>…]` 只运行已经选中的组里点到名的子测试。没点到的不运行，也不打 `TEST` 行。`compare_selfcheck` 与 `device_created` 每次都运行。名字必须是某组里的子测试名，并且这次命令选中了那一组。写错或没选中该组时，进程打出错误后退出。某一项会终止进程时，用 `-only` 把其余各项分到各自的进程里运行。
- 三者可与 `-cs`、`-uav`、`-sm5`、`-pipe` 叠加，几组依次执行（`compare_selfcheck` 与 `device_created` 只运行一次）；`-rep`、`-fmt`、`-f111` 也可以同时给，`-opt` 同样可以叠加。
- 参数 `-fl`、`-warp`、`-luid`、`-swdll`、`-t` 的含义见[探针公共框架与 WARP 比对](../probe-framework/README.md)的"用法"一节。
- `-rep` 的两项子测试不建资源、不画图，也不读回比对；它们只建设备、查能力，结果全部打在标准输出。
- `-fmt`、`-f111`、`-opt`、`-tile` 与 `-thrd` 的项都建资源，读回后比对；全部离屏，不建窗口。`-opt` 的 `opt_caps` 只建设备、查能力并打印，其余各项建资源并读回比对；`-thrd` 的 `thrd_caps` 同样只查能力并打印。
- `-f111` 第一组的十项要求两侧设备都是 11_1：顶点与几何阶段的 UAV 与 64 个可读写资源槽是 11.1 的要求，任一侧低于 11_1 时十项都记 SKIP。因此用它时要给 `-fl 11_1`。
- `-f111` 第二组的四项也各自判等级：`tir_cov`、`fsc1_msaa`、`clearview` 要两侧都是 11_1；`uavonly_fsc` 要两侧至少 11_0；16 只在两侧都是 11_1 时运行。因此缺省请求 11_0 时只有 `uavonly_fsc` 运行。
- 两组共十七份字节码（第一组十三份，第二组四份）；`fsc1_msaa` 另外复用第一组的常量色像素着色器。任一编不出时，相关子测试记 SKIP，细节写 `no D3DCompile / shader compile failed`。

## -rep 的两项子测试

| 名 | 负载 | 判据 |
|---|---|---|
| `rep_levels` | 被测与参照两侧各建八次设备：按 `{11_1}`、`{11_0}`、`{10_1}`、`{10_0}` 四档各建一次单档设备，再按 `{11_1}`、`{11_0}`、`{10_1}`、`{11_1, 11_0, 10_1, 10_0}` 四个列表各建一次。每次打一行返回码与运行时给的等级 | 被测侧：列表建出的等级等于该列表成员里单档建出的最高一档。某个列表成员的单档建法全部失败时，该列表也必须失败。参照侧按同一口径算，不符时另打一行 `NOTE`，不计入判据 |
| `rep_options` | 被测与参照两侧各查七类能力结构并原样打印：`D3D11_OPTIONS` 的 14 个字段、`THREADING`、`DOUBLES`、`D3D10_X_HARDWARE_OPTIONS`、`ARCHITECTURE_INFO`、`SHADER_MIN_PRECISION_SUPPORT`、`D3D11_OPTIONS1` | 被测侧是 11_1 设备时，八项 11.1 必需的能力为真；其余字段不作判据。被测侧是 10_1 或 11_0 设备时只打印 |

`rep_levels` 判的是运行时的选择规则：请求一个等级列表时，运行时建出其中可支持的最高一档。用一个等级建不了设备、用包含它的列表能建成，两者不矛盾。被测侧八行的取值与失败细节的格式见 [reference.md](reference.md)。

`rep_options` 的八项必需能力：`OutputMergerLogicOp`、`UAVOnlyRenderingForcedSampleCount`、`ClearView`、`ConstantBufferPartialUpdate`、`ConstantBufferOffsetting`、`MapNoOverwriteOnDynamicConstantBuffer`、`MapNoOverwriteOnDynamicBufferSRV`、`MultisampleRTVWithForcedSampleCountOne`。它们由驱动应答与运行时按 11.1 接口填，依据见 [reference.md](reference.md) 的"D3D11_OPTIONS 的 14 个字段"。

## -fmt 的五项子测试

每项都在被测设备与 WARP 参照设备上各运行一遍、各自读回后比对。纹理与渲染目标都是 16×16，离屏。

| 名 | 负载 | 判据 |
|---|---|---|
| `fmt_bptc` | `BC6H_UF16`、`BC6H_SF16`、`BC7_UNORM`、`BC7_UNORM_SRGB` 各一张 16×16 的纹理；块数据由固定种子生成，块首只写合法模式码（避开保留模式）。计算着色器用 `Texture2D.Load` 读每个纹素（块压缩格式按 4×4 块对齐读），写进 `float4` 缓冲 | `BC6H_UF16`、`BC6H_SF16`、`BC7_UNORM` 两边逐位相同。`BC7_UNORM_SRGB` 的 RGB 各自按 sRGB 曲线换回 8 位码（四舍五入）后相同，alpha 按 UNORM 8 位码比。码不同时打出两侧的浮点值与 8 位码 |
| `fmt_16bpp` | `B5G6R5_UNORM`、`B5G5R5A1_UNORM`、`B4G4R4A4_UNORM` 各一张固定图样的 16×16 纹理，计算着色器逐纹素 `Load` 写进 `float4` 缓冲 | 两边逐位相同。不同时打出前 4 个纹素的解码值与首个不一致的纹素号 |
| `fmt_16bpp_rt565` | `B5G6R5_UNORM`：清屏后画常量色的全屏三角并开 SRC_ALPHA/INV_SRC_ALPHA 的 alpha 混合；另建 4 倍多重采样的同格式目标，画同一个三角形后 `ResolveSubresource` | 混合与解析的读回两边每字节差 ≤ 1，且都与按 D3D 换算算出的期望值差 ≤ 1 |
| `fmt_16bpp_rt5551` | 同上，格式换 `B5G5R5A1_UNORM` | 同上 |
| `fmt_16bpp_rt4444` | 同上，格式换 `B4G4R4A4_UNORM` | 同上 |

- 采样项里非 sRGB 格式只要两边逐位相同：UNORM 与块压缩的解码舍入方式没有规定，不比对 CPU 算的浮点期望值。`BC7_UNORM_SRGB` 的 RGB 由纹理单元从 sRGB 换成线性浮点，末几位随实现不同。因此两侧各自换回 8 位码再比，不比浮点的逐位。
- 渲染项（三个 `fmt_16bpp_rt*`）另外比对 CPU 算的期望值：像素着色器常量是 (0.375, 0.25, 0.875, 0.75)、混合清屏色是 (0, 0.5, 0.25, 1)、多重采样清屏色是 (0.125, 0.25, 0.5, 1)，各通道乘满量程后都不在半格上，UNORM 的换算方向不影响结果。这一遍抓"两边都错"，例如绘制没落地、整张停在清屏色。
- 全屏三角盖住每个像素的全部采样，解析结果与两边的采样位置图样无关，因此解析项的容差只留给颜色换算。二次全屏三角用 `SV_VertexID` 生成，不绑顶点缓冲。
- 渲染项必须满足格式支持位：参照侧（WARP）缺 `RENDERTARGET`、`BLENDABLE` 或 `MULTISAMPLE_RENDERTARGET` 时整项记 SKIP 并写出缺的位；被测侧缺位记 FAIL。WARP 在本机上三个格式都报这三位，实测没有 SKIP。数据的生成方式见 [reference.md](reference.md) 的"fmt 子测试的纹理初值与期望值"。

## -f111 的第一组十项子测试

每项都在被测设备与 WARP 参照设备上各运行一遍、读回后比对，全部离屏。两侧设备都须是 11_1。

| 名 | 负载 | 判据 |
|---|---|---|
| `uavs_vs` | 顶点着色器对 `RWByteAddressBuffer` 原子加 1 并按顶点号写值；先画非索引的 30 个顶点 × 2 个实例，再画 12 个索引引用 6 个顶点 | 写的值逐位相同；非索引计数恰为 60；带索引计数两侧各在 [6, 12] |
| `uavs_gs` | 12 个顶点画 4 个三角形，几何着色器按 `SV_PrimitiveID` 写结构化缓冲的一个元素并把三角形送出；另有一个 64×64 渲染目标，内容不进判据 | 两侧与期望值都逐位相同：图元号 0～3 的值为 1、6、11、16，其余元素留在哨兵 |
| `uavs_gs_ret` | 四个三角形各占 16×16 渲染目标的一个象限；GS 对 `u0` 的原始缓冲 `InterlockedAdd(0, 1, r)`，`r` 经 `nointerpolation uint` 输出给 PS，PS 按 `r` 写 `u1` 的 `g_seen[r] = r×3+1`；`Draw(12, 0)` | 两侧与期望值逐位相同：`g_count = {4, 0xdeadbeef}`，`g_seen = {1, 4, 7, 10, 0xdeadbeef×4}`；返回值全变 0 时只有 `g_seen[0]` 被写，判 FAIL |
| `uavs_gs_ret_idx` | 同 `uavs_gs_ret`，用 `R16_UINT` 索引 0～11 调 `DrawIndexed(12, 0, 0)`，覆盖图元重启展开路径 | 同 `uavs_gs_ret` |
| `uavs_gs_ret_ind` | 同 `uavs_gs_ret`，参数缓冲 `{12, 1, 0, 0}` 带 `DRAWINDIRECT_ARGS`，调 `DrawInstancedIndirect`，覆盖数量在 GPU 上的路径 | 同 `uavs_gs_ret` |
| `uavs_vs_ps` | 一次全屏三角的绘制里顶点着色器写 `u1` 的结构化缓冲、像素着色器写 `u2` 的 `R32_UINT` 纹理，另有 1 个渲染目标 | `u1`、`u2` 逐位相同；渲染目标按每字节容差 1 |
| `uavs_vs_indirect` | 计算着色器把绘制参数写进 `DRAWINDIRECT_ARGS` 缓冲；`DrawInstancedIndirect` 与 `DrawIndexedInstancedIndirect` 各画一遍，再用同参数直接画一遍 | 间接与直接逐位相同；非索引计数恰为 60，带索引计数两侧各在 [6, 12] |
| `uav64_cs` | 计算着色器绑 `u0`～`u63`，各写自己的槽号 | 逐位相同，且等于 0～63 |
| `uav64_om` | 1 个渲染目标加 `u1`～`u63` 的像素着色器，各写自己的槽号；`u0` 不绑 | 逐位相同；元素 0 留在哨兵，1～63 等于槽号 |
| `uav64_counter` | `u0`、`u40`、`u63` 三个追加缓冲各追加 64 项，`CopyStructureCount` 读回三个计数 | 三个计数都是 64，第 4 个字仍是哨兵；追加内容按多重集合相同，且三个缓冲都是 0～63 |

- 顶点与几何阶段的 UAV 与 64 个槽都是 11.1 的要求（功能等级表，加上 11.0 只有 8 个 UAV 槽的上限），因此整组只在两侧都是 11_1 时运行。
- `uavs_vs` 与 `uavs_vs_indirect` 的绘制只绑 UAV、不绑渲染目标（11.1 的 UAV-only 绘制），顶点阶段仍然执行。
- 用 `-swdll` 时 `uavs_vs_indirect` 记 SKIP，细节是 `software screen stores typed buffer UAV by resource format, not view format`：软件屏按资源格式 `R8_UINT` 存有类型缓冲 UAV，计算着色器写进参数缓冲的绘制参数无法按 32 位字读出。其余九项照旧运行，这一项的判据以板上 panfrost 路径为准。
- 每项的写入由固定算式或固定图元决定，两侧与期望值都比：只比两侧时"两边都没写"会误判为通过。
- 64 个槽在设备上逐槽建一个 1 元素的结构化缓冲与视图。同一个资源同时绑到多个 UAV 槽会被运行时判为重叠，写入不落地（电脑实测），因此不由一个缓冲切出 64 个视图。

## -f111 的第二组四项子测试

每项都在被测设备与 WARP 参照设备上各运行一遍、读回后比对，全部离屏。四项的三角形共用同一组顶点：左下与右上各一块，斜边斜率不同，两块之间留空隙（坐标见 [reference.md](reference.md)）。

| 名 | 负载 | 判据 |
|---|---|---|
| `tir_cov` | 64×64 单采样 `R32_UINT` 渲染目标，强制采样数 4、8、16 各画一遍两块三角形，像素着色器输出 `countbits(SV_Coverage)`；另用 2 画一遍 | 4、8、16 逐像素相同，且每侧的最大值等于该取值（最内侧的像素被全部采样覆盖）；2 只打印：两侧都能创建状态时打印不同的像素数，参照侧无法创建时只在本侧运行一遍并打印覆盖统计；不进判据 |
| `uavonly_fsc` | 不绑 RTV 与 DSV，视口 64×64，像素着色器把覆盖位数原子加进 `RWTexture2D<uint>`；强制采样数 0、1、4、8，两侧都是 11_1 时加 16；再在视口偏移 (4000, 4000) 画一个盖满 8×8 的三角形，像素着色器减去偏移写回纹理左上角 | 主图逐纹素相同且每侧都有写入；补丁图的左上 8×8 等于 max(1, 取值)，其余为 0。11_0 设备上不运行 16 |
| `fsc1_msaa` | 4 倍多重采样的 `R8G8B8A8_UNORM` 目标、强制采样数 1，画同一对三角形，解析到单采样目标后读回 | 逐像素相同，且每侧与按像素中心算的期望图逐字节相同 |
| `clearview` | `ClearView` 清三份视图：`R32_UINT` 纹理 UAV（两个矩形，颜色 235.7、-1、NaN、1e10）、`R8G8B8A8_UNORM` 二维数组 UAV（2 层，一个矩形）、`R32_UINT` 缓冲 UAV（矩形左右按元素范围给 4～11）。被测设备报 `D3D11_OPTIONS1.ClearViewAlsoSupportsDepthOnlyFormats` 为 1 时另清 `D32_FLOAT` DSV（一个矩形） | 已清的各份资源逐位相同，且矩形内是按格式换算的颜色、矩形外停在哨兵（纹理与缓冲）或 0.25（深度）。该字段为 0 时不比深度矩形，PASS 行写明深度矩形没有运行 |

- `tir_cov` 的最大值判据抓"两边都没有覆盖位"：驱动只报 1 位时最大值是 1，不等于强制采样数。`tir_cov` 的 2 遍在 WARP 上无法创建光栅状态（`CreateRasterizerState1` 返回 `0x80070057`），此时两侧各打一行 `NOTE` 说明没有运行；参照侧拒绝时仍在本侧运行一遍并打印覆盖统计。这一遍不进判据。
- 用 `-swdll` 时，软件屏拒绝大于 1 的强制采样数。`tir_cov` 的取值都大于 1，整项记 SKIP，细节是 `software screen rejects ForcedSampleCount > 1`。
- `uavonly_fsc` 的补丁验证"无附件帧缓冲不把片元范围截到纹理尺寸"：视口在 (4000, 4000)，若驱动按 64×64 截断，这块补丁不会被着色，读回停在 0。强制采样数 0 与 1 都按单采样光栅化，覆盖位只有 1 位，补丁的期望值是 1。
- `fsc1_msaa` 的期望图按像素中心是否落在两块三角形内算，因此判据不含采样位置图样；这也是强制采样数 1 的定义（按单采样图样光栅化，颜色写到全部采样）。
- `clearview` 的清屏色按微软文档换算：整数格式的浮点颜色向零取整、越界与 INF 夹到范围、NaN 为 0，因此 235.7 落到 235；UNORM 按满量程换算；深度取 `Color[0]`。数组视图的每个矩形对每一层都清一遍。缓冲的矩形 `top` 为 0、`bottom` 为 1，`left`～`right` 是元素范围。
- `clearview` 的深度矩形按被测设备的 `D3D11_OPTIONS1.ClearViewAlsoSupportsDepthOnlyFormats` 决定：该字段为 0 时，运行时不把只含深度的 `ClearView` 送进驱动，深度停在调用前的值，比出来的差异不是驱动的行为。因此两侧都不建这份资源、都不发这一条，只比其余三份。WARP 报 1；开发板实测 ARM64、x64、x86 都报 0，电脑上的软件屏也报 0。

## -opt 的二十四项子测试

每项都在被测设备与 WARP 参照设备上各查一遍或各运行一遍，全部离屏。

| 名 | 负载 | 判据 |
|---|---|---|
| `opt_caps` | 两边各查六类能力结构并原样打印：`D3D11_OPTIONS1`、`D3D11_OPTIONS2`、`D3D11_OPTIONS3`、`SHADER_CACHE`、`MARKER_SUPPORT`、`GPU_VIRTUAL_ADDRESS_SUPPORT`；接口档取 `RK_UMD_DDI`，未设时按能力字段推断下界 | 本项目设备的字段等于按接口档与功能等级推出的值；不等时写字段名、实际值与期望值。WARP 与其它厂商的适配器只打印 |
| `opt_map_buf` | 两个带 CPU 访问标志的默认缓冲：输入缓冲 `Map` 写、计算着色器经 SRV 读并经 UAV 写进输出缓冲，最后 `Map` 读输出缓冲 | 两侧逐字节相同，且与按固定算式计算出的期望值逐字节相同。`-swdll` 上软件屏的 `Map(READ)` 看不到计算 UAV 写，逐位比对记 SKIP，上板由 panfrost 判 |
| `opt_map_tex` | 16×16 `R8G8B8A8_UNORM`、`D3D11_TEXTURE_LAYOUT_ROW_MAJOR` 的默认纹理：`Map` 写（按映射行距逐行写），`CopyResource` 到不带 CPU 访问的副本后采样，最后 `Map` 读原纹理 | 读回等于写入的值；采样结果与读回逐字节相同，两侧也逐字节相同。WARP 不支持时只判本项目设备 |
| `opt_sref` | `ps_5_0` 写 `SV_StencilRef=90`，模板操作 `REPLACE` 把参考值写进模板缓冲，第一遍只画左半幅；第二遍按模板测试（`EQUAL` 参考值）画全屏三角 | 左侧 32 列是第二遍的颜色、右侧停在清屏黑，两侧逐像素相同且与期望图逐像素相同。两侧的 `PSSpecifiedStencilRefSupported` 都为 1 才运行 |
| `opt_tuav_set` | 15 个成组格式各一张 8×8 纹理，计算着色器用 `RWTexture2D` 读每个纹素，把读到的值写进 64 个 `uint4` 的结构化缓冲 | 逐位相同（UNORM 容差 0）：与被测格式的 CPU 期望值、与参照侧都逐位相同。`TypedUAVLoadAdditionalFormats` 两侧都为 1 才运行。`-swdll` 上只打印格式清单，逐位比对记 SKIP，上板由 panfrost 判 |
| `opt_tuav_opt` | 其余 25 个有类型 UAV 写格式逐个查 `D3D11_FEATURE_FORMAT_SUPPORT2` 并打印两边的位表；两边都有 `UAV_TYPED_LOAD` 位的做与 `opt_tuav_set` 相同的读回比对 | 位表原样打印；参与比对的格式逐位相同且与期望值相同。本项目设备报告了 `UAV_TYPED_LOAD` 但比对不同判失败，两边都没有该位时记 SKIP。`-swdll` 上只打印位表，逐位比对记 SKIP，上板由 panfrost 判 |
| `opt_vpidx_one` | 16×16、一个视口；顶点着色器与几何着色器各一段写 `SV_ViewportArrayIndex=0`，同时输出两个普通 varying，像素着色器只按普通 varying 出色 | 整幅与期望图、参照侧逐像素相同，容差 1。顶点那一段要两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1，不满足时只运行几何着色器那一段 |
| `opt_rtidx_psread` | 16×16、9 层二维数组；几何着色器与顶点着色器各一段按实例号写 `SV_RenderTargetArrayIndex`，像素着色器读它与一个普通 varying | 逐层与期望图、参照侧相同，容差 1。顶点那一段的条件同上 |
| `opt_clipdist` | 16×16；顶点、几何、域着色器各一遍写两个分量的 `SV_ClipDistance`（裁掉左边与上边各四分之一）与两个普通 varying，像素着色器只读普通 varying；先一个视口、再 16 个视口 | 每一遍整幅与期望图、参照侧逐像素相同，容差 1。外壳或域着色器建不成时只跳过域那两遍 |
| `opt_vp16` | 128×128 渲染目标上 16 个视口各占一个 32×32 的格子，位置、宽高与裁剪框各不相同；几何着色器按实例号写 `SV_ViewportArrayIndex`，画 16 个实例后再画一个固定写 16 的实例 | 逐像素与期望图、参照侧相同，容差 1。越界的 16 按 D3D 规则落到第 0 个视口与裁剪框，因此第 0 格最后是越界实例的颜色 |
| `opt_rtidx_gs` | 16 层二维数组，每层整幅涂上自己的颜色，几何着色器按实例号写 `SV_RenderTargetArrayIndex`；另一阶段建 256 层数组，只画第 0 与第 255 层，另读第 1 层 | 16 层逐层与期望图、参照侧相同；256 层的首尾两层有内容、第 1 层仍是清屏色，容差 1 |
| `opt_rtidx_ir` | 单层与 9 层 64×64 渲染目标，几何着色器按实例号映射层号；每层提交 30000 个三角形，9 层跨过第 8 层 tiler 描述符边界 | 单层和 9 层逐层与期望图、参照侧相同，容差 1；着色器编不出时 SKIP |
| `opt_rtidx_cube` | 9 层二维数组（跨过每 8 层一个 tiler 描述符的分界）与 6 面立方纹理，几何着色器按实例号写 `SV_RenderTargetArrayIndex` | 9 层与 6 个面逐层与期望图、参照侧相同，容差 1 |
| `opt_vprt_vs` | 16 层二维数组、4×4 个 16×16 格子里的 12×12 视口；顶点着色器同时写 `SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex`，16 个实例各写层号 i 与视口号 15−i | 每层只有自己的格子有颜色，格子位置按 15−i 映射，逐层与期望图、参照侧相同，容差 1。两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1 才运行 |
| `opt_vprt_ds` | 同上的层与视口；外壳着色器把 3 个控制点原样传出，域着色器同时写两个下标 | 同上。两侧的能力位都为 1 且能建出外壳与域着色器才运行 |
| `opt_vp16_ds` | 64×64、16 个 12×12 视口与各自缩进的 16 个裁剪框，开裁剪；曲面细分绘制，域着色器不写视口号，只写位置与两个普通 varying | 只有 0 号裁剪框有颜色，整幅与期望图、参照侧相同，容差 1。外壳或域着色器建不成时 SKIP |
| `opt_vprt_oor` | 64×64、4 层二维数组、16 个视口；几何着色器写视口号 5、16、3、0xffffffff、7 与层号 2、1、4、0xffffffff、257，像素着色器读两个下标与一个普通 varying；顶点着色器再画一遍，视口号取范围内的 5、0、3、0、7 | 越界视口号用 0 号视口，越界层号画到第 0 层，像素着色器读到原值；逐层与期望图、参照侧相同，容差 1。顶点那一遍的条件同 `opt_vpidx_one` |
| `opt_culldist` | 16×16、一个视口；顶点、几何着色器各一遍写一个 `SV_ClipDistance`（裁掉左边 4 列）与两个分量的 `SV_CullDistance`，画两个全屏三角：一个的两个剔除距离都有正有负，另一个的第二个剔除距离三个顶点都为负；像素着色器只读两个普通 varying | 第二个三角整个剔除，第一个照画不裁：左 4 列清屏黑、其余是第一个三角的颜色，每一遍与期望图、参照侧逐像素相同，容差 1 |
| `opt_clip_psread` | 16×16、一个视口；顶点着色器写 `float4` 的 `SV_ClipDistance0` 与 `float2` 的 `SV_ClipDistance1`（都大于 0）与一个普通 varying，像素着色器读两个寄存器的分量与普通 varying 出色 | 整幅 (64,200,120)，与期望图、参照侧逐像素相同，容差 1 |
| `opt_clip_tess_cp` | 16×16、一个视口、三角形域；`SV_ClipDistance0` 排在位置与两个普通 varying 之后，顶点着色器写它，外壳控制点阶段原样传给域（fxc 把控制点阶段优化成隐式直通），域按 `SV_DomainLocation` 从 `OutputPatch` 插值后写出，x/y 分量裁掉左边与上边各四分之一；像素着色器只读普通 varying | 整幅与期望图、参照侧逐像素相同，容差 1。外壳或域着色器建不成时 FAIL（定向回归不降级）。fxc 的 `hs_5_0`、`ds_5_0` 只接受 `SV_ClipDistance0`，第二组语义的接口编不出来 |
| `opt_clip_psread1` | 16×16、一个视口；顶点着色器与 `opt_clip_psread` 相同，像素着色器保留完整的上游接口类型、指令只读 `SV_ClipDistance1`，输出 `(c1.x, c1.y, 120/255)` | 整幅 (200,220,120)，与期望图、参照侧逐像素相同，容差 1。R/G 读成 40/80 是第二寄存器错编成了第一寄存器 |
| `opt_clip_ps_partial` | 16×16、一个视口；顶点着色器与 `opt_clip_psread` 相同。两个像素着色器的输入签名都只含 `SV_ClipDistance1`：一个在 `v2` 放上游没有的 `TEXCOORD7`、`SV_ClipDistance1` 在 `v3.xy`；一个只声明位置与 `SV_ClipDistance1`（fxc 排在 `v1.xy`）。都输出 `(c1.x, c1.y, 120/255)`，先后各画一次 | 按寄存器号对接：前一个整幅 (200,220,120)，后一个整幅 (64,128,120)（上游 `o1` 是 `COLOR0`），各自与期望图、参照侧逐像素相同，容差 1。R/G 读成 40/80 是距离输入按像素着色器自己的签名编号 |
| `opt_clip_gs_read` | 16×16、一个视口；顶点着色器与 `opt_clip_psread` 相同。三个几何着色器原样发出三角形，把读到的距离写进 `COLOR0`，像素着色器输出 `COLOR0`：`full` 的输入签名是完整上游接口，读 `c1.x`、`c1.y`、`c0.z`；`hole` 在 `v2` 放上游没有的 `TEXCOORD7`、`SV_ClipDistance1` 在 `v3.xy`；`pack` 只声明位置与 `SV_ClipDistance1`（fxc 排在 `v1.xy`），后两个的蓝色是常量 120/255 | 按寄存器号对接：依次整幅 (200,220,120)、(200,220,120)、(64,128,120)，各自与期望图、参照侧逐像素相同，容差 1 |
| `opt_vp_unset` | 64×64、设 4 个 12×12 视口、不开裁剪框；几何着色器按实例号写视口号 0、4、1、8、2、15、3；整组运行时在一对新设备上运行 | 只有 0～3 号格子有颜色，视口号 4、8、15（没设过的视口）的图元一个像素都不画；与期望图、参照侧逐像素相同，容差 1 |

- `opt_caps` 的接口档：`RK_UMD_DDI` 取 `111`、`13`、`20`、`21`、`22`、`26` 时按该档；不设或取值不在集合时，`MapOnDefaultBuffers=1` 推断为 1.3 以上，`MapOnDefaultTextures`、`UnifiedMemoryArchitecture`、`TypedUAVLoadAdditionalFormats`、`PSSpecifiedStencilRefSupported` 或 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 非 0 推断为 2.0 以上，`SHADER_CACHE.SupportFlags` 非 0 推断为 2.2 以上。`GPU_VIRTUAL_ADDRESS_SUPPORT` 不用于推断接口档：本项目设备在 1.1 与 1.3 接口档实测均为 38/38。这样缺省接口档改档后不必改探针。
- 平铺档由驱动回答，应用侧看不到原始的类型 136 回答。`opt_caps` 因此核对它的关系而不是钉死 0 或 1：`D3D11_OPTIONS1.TiledResourcesTier` 等于 `D3D11_OPTIONS2.TiledResourcesTier` 夹到 2，`MinMaxFiltering` 只在档为 2 以上时为 1，`ClearViewAlsoSupportsDepthOnlyFormats` 只在档为 1 以上时为 1。
- `opt_caps` 的其它字段：`ROVsSupported`、`ConservativeRasterizationTier`、`StandardSwizzle` 与 `MARKER_SUPPORT.Profile` 恒为 0；`UnifiedMemoryArchitecture`、`MapOnDefaultTextures`、`TypedUAVLoadAdditionalFormats` 在 2.0 以上的接口档为 1；`PSSpecifiedStencilRefSupported` 与 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 另要求 11_1；`MaxGPUVirtualAddressBitsPerResource` 与 `MaxGPUVirtualAddressBitsPerProcess` 在 2.0 以上为 40，1.1 与 1.3 接口档实测均为 38；`SHADER_CACHE.SupportFlags` 在 2.2 以上为 `D3D11_SHADER_CACHE_SUPPORT_AUTOMATIC_INPROC_CACHE`。
- `opt_map_buf` 默认缓冲的绑定标志只放 `D3D11_BIND_SHADER_RESOURCE`（输入）或 `D3D11_BIND_UNORDERED_ACCESS`（输出），CPU 访问标志分别是写、读，`MiscFlags` 为 0。输入与输出分成两个资源，避免运行时把同时绑 SRV 与 UAV 的同一资源判为冲突。
- `opt_map_tex` 的默认纹理建时不带绑定标志。电脑实测带 CPU 访问标志的默认纹理在这是 `CreateTexture2D1` 回 `E_INVALIDARG` 的任一绑定标志组合都建不成，只有 `BindFlags=0` 能建；采样因此经一份不带 CPU 访问的副本，`Map` 写与 `Map` 读仍落在原纹理上。
- 参照侧 `MapOnDefaultTextures` 为 0、建不成或读回不成功时，`opt_map_tex` 仍在本项目设备上运行并与 CPU 期望图比；参照侧不可用时 PASS 行写 `dut only` 与原因。被测侧 `MapOnDefaultTextures` 为 0 时整项 SKIP。
- `opt_sref` 的负载用 `D24_UNORM_S8_UINT` 深度模板：第一遍只画左半幅（x 从 −1 到 0）写参考值 90 与颜色 (0.25, 0.75, 0, 1)，第二遍画全屏三角，模板测试 `EQUAL` 90 通过才写颜色 (0.75, 0.25, 0.5, 1)。深度测试关掉，两遍之间只有画序。左右各 32 列，像素中心不落在分界线上，期望图按列号判。
- `opt_sref` 的绘制色按 UNORM 转成 8 位码：`0.25×255=63.75` 得 `0x40`，`0.75×255=191.25` 得 `0xBF`，`0.5×255=127.5` 按 round-to-nearest-even 得 128（`0x80`）；清屏色为 `0x00/0x00/0x00/0xFF`。逐像素按容差 0 比。
- `opt_tuav_set` 与 `opt_tuav_opt` 的读回统一成 64 个 `uint4`：float 格式写值本身的位样，uint / sint 写整数（sint 按补码），UNORM / SNORM 由着色器乘满量程、四舍五入回整数码，缺的分量补 0。初值只用能精确表示的值（0、1、2、−1、0.5；UNORM/SNORM 用 0、1、满量程及其邻值），因此 CPU 期望值与设备读回应当逐位相同；UNORM 比整数码而不是浮点位样，避免两种实现的换算差最后一位。
- `opt_tuav_set` 的 15 个格式是 `D3D11_OPTIONS2.TypedUAVLoadAdditionalFormats` 为真时保证可读的附加格式：`R32G32B32A32` 与 `R16G16B16A16` 的 `FLOAT`、`UINT`、`SINT`（各 3 个），`R8G8B8A8` 的 `UNORM`、`UINT`、`SINT`（3 个），`R16` 的 `FLOAT`、`UINT`、`SINT`（3 个），`R8` 的 `UNORM`、`UINT`、`SINT`（3 个）。其余 25 个 11_0 有类型 UAV 写格式由 `opt_tuav_opt` 逐格式查询；`A8_UNORM` 的 typed load 按 `(0,0,0,A)` 映射；用 `RWTexture2D<float4>` 读取 `.w`（A 通道），再放入输出 `uint4.x` 与 CPU 期望码比对。
- `opt_tuav_opt` 的位表一行一个格式，写两边 `D3D11_FEATURE_FORMAT_SUPPORT2` 的完整值。运行时按 11_0 的格式表回答这些位，不读驱动 DDI 的 `UAV_WRITES` / `UAV_READS`，因此位表有值不等于驱动真的能读；这一项的意义正是用读回验证。
- `opt_vp16` 的 16 个视口按 4×4 排列，视口的左、上各按序号缩进 1～3 像素，宽高各按序号取 27 或 28；裁剪框再缩进 1～2 像素并完全落在视口内，因此期望图按裁剪框涂色。像素中心都落在整数边界之间，取舍没有歧义。
- `opt_vp16` 的越界实例单独画一遍：几何着色器固定写 `SV_ViewportArrayIndex=16`。D3D 的规则是 [0, n−1] 以外的值按 0 索引视口，因此它盖在第 0 个视口上，颜色由固定算式给出；第二遍在各组命令流中位于第一遍之后，重叠部分的颜色由调用次序决定。
- `SV_InstanceID` 每次都从 0 起，`DrawInstanced` 的 `StartInstanceLocation` 只影响按实例步进读取顶点缓冲，不改变 `SV_InstanceID`。因此分层用例用几何着色器把实例号映射到层号，不用起始实例参数。
- `opt_rtidx_gs` 的 256 层阶段只提交两个实例：第 0 个写第 0 层、其余写第 255 层，因此中间各层没有被绘制。读回只取第 0、1、255 层，第 1 层用于确认没有写错层；256 层的地址上限与每 8 层一个 tiler 描述符由开发板的泛化路径验证。
- `opt_rtidx_ir` 的每个实例都是一个全屏三角形，实例号除以 30000 得到层号；单层批有 30000 个三角形，9 层批有 270000 个三角形，逐层读回 64×64 全幅。这个数量用于在缩小 tiler 堆的板上判据中稳定触发多次 OOM。
- `opt_rtidx_cube` 的立方纹理按 `D3D11_RESOURCE_MISC_TEXTURECUBE` 建，渲染目标视图是 `ArraySize=6` 的二维数组视图：D3D11 没有立方类型的渲染目标视图，`SV_RenderTargetArrayIndex` 的层号就是面号。
- `opt_vprt_vs` 与 `opt_vprt_ds` 的 16 个视口落在 64×64 目标的 4×4 个 16×16 格子里，每个实例写层号 i 与视口号 15−i，每层只有第 15−i 个格子有颜色；一次绘制同时核对两个下标。域着色器写下标要两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1；外壳或域着色器建不成时整项 SKIP。
- 视口与分层的绘制项都先与 CPU 期望图比，再与参照侧比：只比两侧时"两边都没画"或"两边都画在第 0 层"会误判为通过。颜色由实例号或层号的固定算式给出，R/G/B 都在 16～223，清屏色为不透明黑，按容差 1 比。

## -tile 的十一项子测试

每项都在被测设备与 WARP 参照设备上各运行一遍，全部离屏。平铺块按 D3D11 规格以块为单位描述区域；平铺资源只支持 `Texture2D[Array]`（含立方）与缓冲，只支持 `DEFAULT`，含模板的格式不支持（规格 5.9.2.3、5.9.2.5.1）。

| 名 | 负载 | 判据 |
|---|---|---|
| `tile_caps` | 两边各建一份 512×512 `R8G8B8A8_UNORM`、10 个 mip 的平铺纹理与一份 131072 字节的平铺缓冲，用 `ID3D11Device2::GetResourceTiling` 取块数与标准块形状、打包 mip 的个数；打印 `D3D11_OPTIONS1` 与 `D3D11_OPTIONS2` 的两个平铺档；逐个查 7 个颜色与缓冲格式的 `FORMAT_SUPPORT2` 并打印 `TILED` 位 | 纹理与缓冲的标准块形状两边相同，缓冲块数两边相同（由大小除以 64 KiB 确定）。纹理总块数、打包 mip 的个数与打包块起点只打印：实现可以打包也可以不打包，纹理总块数随之不同。格式位只打印 |
| `tile_map_tex2d` | 512×512 `R8G8B8A8_UNORM`、1 个 mip 的平铺纹理；一行 4 块里前 3 块映到池，第 4 块映成 NULL；`UpdateTiles` 按块写固定图样，计算着色器经 SRV 用 `Load` 读已映射的 384×128 区域并写进结构化缓冲 | 已映射的范围与被测格式的 CPU 期望值逐位相同，也与参照侧逐位相同。不读未映射的第 4 块：Tier 1 下读 NULL 块未定义 |
| `tile_map_buf` | 4 块平铺缓冲，4 块全部映射到池；计算着色器先经 UAV 写入固定图样，再经 SRV 把全部字读进输出缓冲 | 输出与被测格式的 CPU 期望值逐字节相同，也与参照侧逐字节相同 |
| `tile_copy_tiles` | 平铺缓冲 A 与 B 各 4 块，分别映射到同一个池的前 4 块与后 4 块；A 用 `UpdateTiles` 写图样，`CopyTiles` 把 A 拷进线性缓冲，再把线性缓冲拷进 B；读回线性缓冲，并经 SRV 读回 B | 线性缓冲与 B 都与 CPU 期望值逐字节相同，也与参照侧逐字节相同 |
| `tile_copy_mappings` | 平铺缓冲 A 映射 4 块并写入图样；`CopyTileMappings` 把 A 的映射复制到 B；先经 A 的 SRV 读一遍，再在 A 与 B 之间加 `TiledResourceBarrier`，最后经 B 读一遍 | 经 A 与经 B 的读回都与 CPU 期望值逐字节相同，彼此也相同；参照侧同样比 |
| `tile_alias` | 4 块平铺缓冲、2 块池：资源块 0、1 都映到池块 0，资源块 2、3 用 `REUSE_SINGLE_TILE` 映到池块 1；经资源块 0 与 2 各写一次后，经 SRV 读全部 4 块 | 两块别名读回同一份内容，4 块都与 CPU 期望值逐字节相同，也与参照侧相同 |
| `tile_resize` | 池从 4 块增至 8 块，映射新缓冲 B；缩回 4 块后读 A 与 B（B 的映射在池尾之外）；再增至 8 块并映射 C；三个阶段各读一次 | A、B（缩小后）、A、B、C（再增长后）五段都与各自的 CPU 期望值逐字节相同，也与参照侧相同 |
| `tile_mips` | 512×512、10 个 mip 的 `R8G8B8A8_UNORM` 平铺纹理，全部块映射到池；`UpdateTiles` 写满 mip 0 后 `GenerateMips`，再逐级经 SRV 读回 | 各 mip 与 WARP 参照逐字节容差 1；mip 0 另与被测格式的 CPU 期望值逐位相同。参考侧不可用时 SKIP：除 mip 0 外的各级没有独立的 CPU 期望值 |
| `tile_msaa4x` | 128×128、4 个采样的平铺 `R8G8B8A8_UNORM` 渲染目标，全部块映射；清成黑后画右半幅三角形，解析到单采样普通目标并读回 | 与 CPU 期望图和参照侧都逐字节容差 1：左 64 列是清屏黑，右 64 列是像素着色器的颜色 |
| `tile_rt_uav` | 128×128 平铺 `R32_UINT` 渲染目标：整幅画颜色 A，改映射到池里另一块（块内容由辅助平铺纹理先写满图样），画右半幅颜色 B，再用 UAV 写左上 16×16 块，最后经 SRV 读回整张 | 逐像素与被测格式的 CPU 期望值、参照侧都逐位相同；改映射次序错了时左半幅会变成颜色 A，期望值能抓出来 |
| `tile_barrier` | 平铺缓冲 A、B 都映到同一组 4 块池块；经 UAV 写 A，调用 `TiledResourceBarrier(A, B)`，再经 SRV 读 B 与 A | 经 B、经 A 的读回都与 CPU 期望值逐字节相同，彼此也相同；参照侧同样比 |

- 平铺档取自 `D3D11_OPTIONS1.TiledResourcesTier`（应用看到的夹到 2）。被测侧为 0 时十一项都记 SKIP，细节写 `dut TiledResourcesTier=0`：运行时不会放行平铺资源，负载无法创建。参照侧为 0 时只在本项目设备上运行，打一行 `NOTE`，PASS 行的末段写 `dut only`；`tile_mips` 例外，记 SKIP（生成出的各级没有 CPU 期望值）。
- `tile_map_tex2d` 的 128×128 是 32 位、1 个采样的标准块形状（规格 5.9.2.8.2），一块正好 64 KiB。`GetResourceTiling` 给出的形状不是 128×128×1 时该项记 FAIL，并打印实际形状。源数据按块连续排列、块内行主序，正是 `UpdateTiles` 的 CPU 布局。
- `tile_map_tex2d` 的图样是 R `(61·块号+13x+7y+5)&0xFF`、G `(29·块号+3x+11y+0xA5)&0xFF`、B `(17·块号+5x+37y)&0xFF`、A `0xFF`；`tile_map_buf` 与两项复制用例的字是 `(字序号>>14)·0x01010101 + 字序号·0x9E3779B9 + 0x5A5A5A5A`（无符号 32 位回绕）。CPU 期望值与着色器用同一条算式，因此"两边都没写"会被期望值捕获；与参照侧再比一遍，捕获"两边同错"。
- `tile_map_tex2d` 的着色器只按已映射的 3 块派发（24×8 个 16×16 线程组），读回 384×128 个 `uint4`。`Load` 不经过采样器，`R8G8B8A8_UNORM` 读出的值乘 255 加 0.5 再取整回 8 位码，避免采样位置与过滤带来的差。
- `tile_copy_tiles` 的线性缓冲是 `DEFAULT`、无绑定标志，第一遍用 `D3D11_TILE_COPY_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER`，第二遍用 `D3D11_TILE_COPY_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE`。平铺缓冲一侧不需要 swizzle（规格 5.9.3.3），两个方向仍走同一份线性缓冲。
- `tile_copy_mappings` 的 A 与 B 都带 `SHADER_RESOURCE`，同一次映射复制后两者指向同一个池的同一组块。写经 A、读经 B 是两个不同的资源，按规格 5.9.3.5 必须在两者之间调用 `TiledResourceBarrier`；本项把这一步也走一遍。
- `tile_alias` 的期望值按池块而不是资源里的全局字序号排：资源块 1 与块 0 是同一个池块，读回的是同一份块内图样，因此期望值把块 0 的内容原样复制给块 1（块 2、3 同理）。按全局字序号排会把别名下的第二块误判成失败。
- `tile_resize` 的缩小按规格 5.9.2.2.2：池尾的映射仍有效，驱动保留这部分内存；缩回 4 块后仍从 B 读回原图样，再增长时先复用原有内存，然后才映射新的 C。
- `tile_mips` 的 10 个 mip 里，512、256、128 的块数固定（16、4、1 块），64 及更小的 mip 是否打包由实现决定。打包信息只打 `NOTE` 行（`tiles`、`packed_mips`、`packed_tiles`、`packed_start`、`standard_mips`），不作判据：与 `tile_caps` 同一口径。全部块用 `bUseBox=FALSE` 一次映射，因为区域跨 mip 与打包 mip 时规格要求如此（规格 5.9.3.1）。
- `tile_msaa4x` 的 4 采样块形状按规格 5.9.2.8.2 宽高各除以 2（32 位格式为 64×64），128×128 目标因此是 4 块。解析到单采样普通目标后再走公共读回；全屏三角形只在右半幅，像素中心都不落在分界线上。
- `tile_rt_uav` 用 `R32_UINT` 而不是 UNORM：绘制、UAV 写入与 SRV 读回都是 32 位整数，期望值可以逐位相同，没有颜色换算的尾数差。第二遍绘制前把资源改映射到池的另一块，块内容由一份辅助平铺纹理先用 `UpdateTiles` 写满；两次访问之间调用 `TiledResourceBarrier`。
- `tile_barrier` 的 A、B 映射到同一组池块，A 用 UAV 写、B 用 SRV 读；两者之间只调一次 `TiledResourceBarrier(A, B)`，不插额外的等 GPU 空闲，屏障必须自己把次序排对（规格 5.9.3.5）。读回还核 A 与 B 彼此相同。
- 每一项都在被测侧失败时记 FAIL，细节写失败在哪一步与 HRESULT；参照侧失败只打 `NOTE`，仍与 CPU 期望值比（`tile_mips` 除外，见上）。着色器编不出时记 SKIP，细节写 `no D3DCompile / shader compile failed`。
- `tile_caps` 打印的 7 个格式是 `R8_UNORM`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT`、`R32G32B32A32_FLOAT`、`BC1_UNORM`、`BC7_UNORM`、`R32_UINT`。深度模板格式不在其中：含模板的格式按规格 5.9.2.5.1 不支持平铺，且运行时拒绝对深度模板格式查 `FORMAT_SUPPORT2`（电脑实测回 `0x80004005`）。

## -thrd 的十二项子测试

每项都在被测设备与 WARP 参照设备上各运行一遍，全部离屏，不建窗口、不交帧。延迟上下文由各侧自己的设备创建：驱动报出自由线程与命令列表能力之后走驱动自己的实现，能力为 0 时由运行时在软件里模拟。

| 名 | 负载 | 判据 |
|---|---|---|
| `thrd_caps` | 两侧各查一次 `D3D11_FEATURE_THREADING`，打印 `DriverConcurrentCreates` 与 `DriverCommandLists` | 查询成功即通过；两个字段只打印。开关关闭或驱动不报命令列表时它们是 0，由开发板判据按开关状态核对 |
| `thrd_dc_draw` | 延迟上下文设 64×64 渲染目标、视口、输入布局、顶点缓冲与着色器，清成红后画一个绿三角（斜边在视口坐标的 -31/64 处，像素中心不落在边上），`FinishCommandList(FALSE)` 后在立即上下文执行 | 与 CPU 期望图逐字节相同（左下半幅绿、其余红），与参照侧逐字节差 ≤ 1 |
| `thrd_dc_restore` | 立即上下文绑目标 A 并清蓝，延迟上下文只清目标 B；同一个列表以 `RestoreContextState=FALSE`、`TRUE` 各执行一次，每次之后在立即上下文上 `OMGetRenderTargets` | `FALSE` 后不剩渲染目标；`TRUE` 后返回的仍是 A。A 全蓝、B 全绿，与参照侧相同 |
| `thrd_dc_inherit` | 立即上下文绑目标并清蓝；延迟上下文只录一个 `Draw`，不设渲染目标；以 `RestoreContextState=TRUE` 执行 | 目标保持蓝色，4096 像素不变：命令列表不继承立即上下文的状态 |
| `thrd_dc_map` | 32 字节动态常量缓冲；两次 `Map(WRITE_DISCARD)`（前半段分别为绿、蓝）各画一次到 A、B；设备支持时再 `Map(WRITE_NO_OVERWRITE)` 把后半段写成 2 | A 全绿、B 全蓝；执行后立即上下文读到的缓冲前半段为 `(0,0,1,1)`、后半段为 2（即最后一次丢弃的内容）；不支持追加时打 `NOTE`，后半段按 22 比；与参照侧相同 |
| `thrd_dc_update_box` | 64×64 默认纹理先整体写一种底色，延迟上下文用带目的框 `(8,4)-(40,20)` 的 `UpdateSubresource` 写另一种颜色，执行后读回 | 框内 512 像素、框外 3584 像素与 CPU 期望相同。被测设备的 `DriverCommandLists=0` 时整项记 SKIP（运行时的模拟有已知问题，见下文） |
| `thrd_dc_nested` | 延迟上下文 A 录一次红色清除得到列表 a；延迟上下文 B 执行 a 之后再画绿三角得到列表 b；立即上下文执行 b | 全绿，与参照侧相同 |
| `thrd_dc_query` | 延迟上下文录 `Begin`／遮挡查询、一次绘制、`End`，结束后立即上下文执行并从查询取像素数 | 两侧都是 4096，且与参照侧的数相同 |
| `thrd_dc_reuse` | 同一个延迟上下文录 100 个只含一次清除的列表，逐个执行并释放；再把一个清除列表执行 3 次 | 无设备移除，读回全绿，与参照侧相同 |
| `thrd_dc_threads` | 4 个线程各用自己的延迟上下文录 50 个列表；每个列表画一个 4×4 小方块，格子序号决定位置、线程号决定颜色；主线程按线程序执行 200 个列表 | 与 CPU 期望图逐像素相同，与参照侧逐字节差 ≤ 1 |
| `thrd_create_mt` | 8 个线程各建 200 组常量缓冲、资源缓冲与采样器并立即释放，同时主线程画 200 帧离屏；两侧各打印一次耗时 | 所有创建成功，最后一帧读回与期望值和参照侧相同（199）；耗时只记录 |
| `thrd_destroy_mt` | 主线程用一张已提交绘制里采样过的纹理画一遍，解绑后由另一个线程释放它；主线程再画 20 帧、`Flush`、读回 | 无设备移除，读回 `(64,128,191)`，与参照侧相同 |

- 判据以 CPU 期望值为准，再与参照侧比一遍：只比两侧时"两边都没写"会被误判为通过。
- `FinishCommandList(FALSE)` 之后延迟上下文回到缺省状态，因此每个命令列表都自己设一遍全部状态；`thrd_dc_threads` 的 50 个列表各自设渲染目标、视口、光栅状态、输入布局、着色器与顶点缓冲。
- 全屏三角的绕序在缺省光栅状态下按背面剔除，因此所有绘制都绑定 `CULL_NONE` 的光栅状态。
- 遮挡查询的数据按 8 字节读取。这个运行时只给 4 字节时 `GetData` 返回 `E_INVALIDARG`（电脑实测；`d3d11probe` 的遮挡查询同样按 8 字节取）。
- `thrd_dc_update_box` 在**被测设备**报 `DriverCommandLists=FALSE` 时整项记 SKIP，细节写 `runtime_emulation_known_issue`：这时运行时在软件里模拟命令列表，带目的框的 `UpdateSubresource` 会把框的偏移错误地施加到源数据（API 页"Calling UpdateSubresource on a Deferred Context"一节）。被测设备支持而**参照侧**不支持时，只在本侧运行、按 CPU 期望值判，PASS 行之前打一行 `NOTE` 说明参照侧不参与比对。
- 8 个线程与 4 个线程的两项在电脑的 WARP 与 NVIDIA 设备上各运行过；`thrd_create_mt` 的耗时只记录，不作判据。
- 十二项都不建窗口、不交帧：绘制只落在离屏渲染目标上，最后经同形状的暂存纹理读回。

## 判据与 SKIP

- `rep_levels` 失败时细节写哪一侧、哪个列表、列表的返回码与得到的等级、成员里单档建出的最高一档。`rep_options` 失败时列出为假的那几项字段名。
- 设备没建成时 `rep_levels`、`rep_options` 与五项 `fmt_*` 都记 SKIP，细节写 `no device`。
- 被测侧 `D3D11_OPTIONS` 的查询失败时，`rep_options` 记 SKIP，细节写返回码：没有这份数据就无法核对这八项。
- 参照侧 `D3D11_OPTIONS` 的查询失败时另打一行 `NOTE`，`rep_options` 的判据不受影响；被测侧的判据不依赖参照侧的数据。参照侧其它六类结构的查询失败只打该结构的 `query failed` 行。
- 任何一侧其它六类结构的查询失败时，该结构打 `query failed` 与原样返回码，不记 SKIP、不计入判据。
- 四份 `-fmt` 的字节码（两个计算着色器加顶点、像素着色器）无法编译（`d3dcompiler_47.dll` 无法获得，或 `D3DCompile` 失败）时，五项 `fmt_*` 都记 SKIP，细节写 `no D3DCompile / shader compile failed`。
- 采样项的纹理无法创建时（`CreateTexture2D`、`CreateShaderResourceView` 或派发失败），该项记 FAIL，细节写哪一侧、失败在负载还是读回，以及 HRESULT。被测侧或参照侧缺 `TEXTURE2D` 位时，前者记 FAIL、后者记 SKIP，都写出缺的位。
- `B4G4R4A4_UNORM` 是 11.1 新增的格式：被测设备等级低于 11_1 且缺该格式的支持位时不作要求，`fmt_16bpp` 打一行 `NOTE` 后不比对这一格式，`fmt_16bpp_rt4444` 在等级低于 11_1 时整项记 SKIP；支持位齐全时仍然比对，其余格式仍然比对，全部格式都不参与时该项记 SKIP。
- 渲染项在格式支持位不足时走上面的 SKIP / FAIL 规则；混合或解析的读回不一致时，细节写哪一步、纹素号、字节号与两边的值。
- `-f111` 的十项在任一侧低于 11_1 时都记 SKIP，细节写两侧等级；设备没建成时同样按 `no device` 记 SKIP。
- `-f111` 的十七份字节码（第一组十三份、第二组四份）与十四项，任一编不出时十四项都记 SKIP，细节写 `no D3DCompile / shader compile failed`。
- `-f111` 的负载无法创建资源或读回不成功时该项记 FAIL，细节写哪一侧、失败在负载还是读回，以及 HRESULT。
- `-f111` 第二组的等级门：`tir_cov`、`fsc1_msaa`、`clearview` 在任一侧低于 11_1 时 SKIP，`uavonly_fsc` 在任一侧低于 11_0 时 SKIP，细节写两侧等级与该项要求的等级。
- 强制采样数的光栅状态无法创建时，参照侧记 SKIP、被测侧记 FAIL，细节写 `ForcedSampleCount` 与 HRESULT。`fsc1_msaa` 另核 4 倍多重采样的渲染目标位与质量级：参照侧缺位或质量级为 0 时 SKIP，被测侧记 FAIL，细节写支持位与质量级。
- `clearview` 的参照侧无法获得 `ID3D11DeviceContext1` 时 SKIP，细节写返回码。被测侧的 `D3D11_FEATURE_D3D11_OPTIONS1` 查询失败时同样 SKIP，细节写返回码：没有这份数据就无法判断深度矩形该不该比。
- 用 `-swdll` 时四项记 SKIP，细节各写软件屏的原因：`uavs_vs_indirect` 写 `software screen stores typed buffer UAV by resource format, not view format`，因为软件屏按资源格式存有类型缓冲 UAV；`tir_cov` 写 `software screen rejects ForcedSampleCount > 1`，因为软件屏拒绝大于 1 的强制采样数；`uavonly_fsc` 写 `software screen coverage read is 0: the fragment executor does not write SV_Coverage`，因为软件屏的片元执行器不写 `SV_Coverage`；`fsc1_msaa` 写 `software screen rejects sample_count>1: multisample render target creation returns 0x8007000e`，因为软件屏无法创建多重采样渲染目标。其余各项仍然运行；`clearview` 的深度矩形按上一条不运行。
- `opt_caps` 在被测侧任一能力结构查询失败时记 SKIP，细节写失败的结构名；参照侧的查询失败只打 `NOTE`，不影响被测侧的判据。
- `opt_map_buf`、`opt_map_tex` 在被测侧 `MapOnDefaultBuffers`、`MapOnDefaultTextures` 为 0 时记 SKIP，细节写字段名与取值；被测侧负载或读回不成功记 FAIL，细节写不成功在哪一步与 HRESULT。参照侧不支持或不成功不影响被测侧的判据：`opt_map_tex` 记 SKIP（被测设备本身是 WARP 时），本项目设备记 PASS 并写 `dut only` 与参照侧的原因。在 `-swdll`（软件屏）上 `opt_map_buf` 记 SKIP，细节写 `software screen Map(READ) does not see compute UAV writes; judged on panfrost`：软件屏的 `Map(READ)` 看不到计算着色器的 UAV 写，加栅栏也不变（见[默认缓冲与默认纹理](../../optional/uma-map-default/testing.md)）。上板由 panfrost 判。
- `opt_sref` 在被测侧 `D3D11_OPTIONS2` 查询失败或 `PSSpecifiedStencilRefSupported` 为 0 时记 SKIP，细节写字段名与取值（查询失败写返回码）。参照侧 `D3D11_OPTIONS2` 查询失败记 FAIL，细节写 `ref D3D11_OPTIONS2 query failed hr=0x<返回码>`；只有查询成功且 `PSSpecifiedStencilRefSupported` 为 0 时才记 SKIP，细节写 `ref PSSpecifiedStencilRefSupported=0`。任一侧负载或读回不成功记 FAIL，细节写不成功在哪一步与 HRESULT。
- `opt_tuav_set` 在被测侧 `D3D11_OPTIONS2` 查询失败或 `TypedUAVLoadAdditionalFormats` 为 0 时记 SKIP，细节写字段名与取值；参照侧该字段为 0 时同样 SKIP。任一份字节码编不出时整项 SKIP，细节写格式名。被测侧一个格式读不回来记 FAIL，细节写格式名、步骤与 HRESULT；参照侧某个格式读不回来时该格式只打 `NOTE`，仍与 CPU 期望值比。在 `-swdll`（软件屏）上只打印 15 个成组格式的清单，逐位比对记 SKIP，细节写 `software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value`：softpipe 按指令格式读，有类型读的翻译把 FLOAT/UNORM/SNORM 改成 `PIPE_FORMAT_NONE`，`NONE` 读不出值。上板由 panfrost 判。
- `opt_tuav_opt` 在两边都没有 `UAV_TYPED_LOAD` 位的格式时记 SKIP，细节写被测侧没有该位的格式数与参照侧不可用的格式数。单个格式的 `FORMAT_SUPPORT2` 查询失败只打 `NOTE`，不参与比对。本项目设备上报了 `UAV_TYPED_LOAD` 但读回不成功或与期望值、参照侧不同时记 FAIL，细节写格式名、首个不同的字与两边的值；只有参照侧读不回来时打 `NOTE`，仍与本项目设备的期望值比。在 `-swdll`（软件屏）上只打印 25 个格式的位表，逐位比对记 SKIP，细节同上；上板由 panfrost 判。
- `opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_vp16`、`opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread`、`opt_vp_unset` 的着色器编不出时记 SKIP，细节写 `no D3DCompile / shader compile failed`。被测侧建资源、绘制或读回不成功记 FAIL，细节写哪一步与 HRESULT；参照侧不成功时打 `NOTE` 并只与期望图比。视口与分层是 10_0 起的要求，不按 11_1 记 SKIP。`opt_clip_tess_cp` 与 `opt_clip_psread1` 是定向回归：外壳或域着色器建不成记 FAIL，不降级。
- `opt_vprt_vs`、`opt_vprt_ds` 在被测侧或参照侧 `D3D11_OPTIONS3` 查询不成功、`VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 为 0 时记 SKIP，细节写返回码或字段名与取值。`opt_vprt_ds` 的外壳或域着色器建不成时也记 SKIP，细节写哪一步与 HRESULT：这项的前提就是这两个阶段能建出来。其余负载或读回不成功、颜色与期望图或参照侧不同记 FAIL。
- `-tile` 的十一项在被测侧 `D3D11_OPTIONS1` 查询失败或 `TiledResourcesTier` 为 0 时都记 SKIP，细节写查询的字段与返回码，或 `dut TiledResourcesTier=0`；被测侧缺 `ID3D11Device2`、`ID3D11DeviceContext2` 也记 SKIP，细节写哪一步与返回码。参照侧同样不可用时只打 `NOTE`，在被测设备上运行并按 CPU 期望值判，PASS 行末段写 `dut only` 与参照侧的原因。
- `-tile` 各项的被测侧负载或读回不成功记 FAIL，细节写失败在哪一步与 HRESULT。`tile_caps` 的 `GetResourceTiling` 返回 0 块或 `tile_map_tex2d` 的块形状不是 128×128×1 记 FAIL，细节写实际取值。着色器编不出时该十一项都记 SKIP，细节写 `no D3DCompile / shader compile failed`。
- 第二组同一项的任一取值不一致时该项记 FAIL，细节写取值与首个不同的字、纹素或字节。失败时另打若干行：`tir_cov` 与 `uavonly_fsc` 每个取值一行，写两侧不同的像素数和两侧每种覆盖位数的像素数；`uav64_cs`、`uav64_om`、`uav64_counter` 打出全部不对的槽号；`fsc1_msaa` 打出不同的像素数与前 4 个不同像素两侧的 RGBA。行的格式见 [reference.md](reference.md)。
- `-thrd` 十二项在被测侧 `D3D11_FEATURE_THREADING` 查询失败时 `thrd_caps` 记 SKIP，细节写返回码；其余各项的负载或读回不成功记 FAIL，细节写哪一步与 HRESULT。参照侧不成功只打 `NOTE`，判据仍落在被测侧的 CPU 期望值上。着色器编不出时除 `thrd_caps` 以外的十一项都记 SKIP，细节写 `no D3DCompile / shader compile failed`；没有设备时整组记 SKIP，细节写 `no device`。
- `thrd_dc_update_box` 的 SKIP 规则见上一节：被测侧不支持命令列表时是 `runtime_emulation_known_issue`，参照侧不支持时只在本侧运行。

## 实测基线

开发板实测（驱动返回 0 的包，运行时模拟命令列表）：

- `arm64` 与 `x64` 两份 `fl11probe.exe -thrd -warp`：末行 `RESULT pass=13 fail=0 skip=1 exit=0 fl=11_0 ref=WARP`。`thrd_caps` 为 `0/0`（参照侧 WARP 为 `1/0`）；唯一 SKIP 是 `thrd_dc_update_box`，细节 `runtime_emulation_known_issue (dut DriverCommandLists=0)`；`thrd_create_mt` 的耗时 arm64 504 ms、x64 662 ms，只记录。
- 全日志没有 `REJECT (… D3D11DDICAPS_THREADING=0 …)` 行：能力返回 0 时运行时不调这 13 个延迟上下文与命令列表槽位。
- 驱动上报自由线程与命令列表能力之后，`thrd_caps` 应为 `1/1`、`thrd_dc_update_box` 应通过；判据见[驱动命令列表与并发创建的测试](../../optional/threading/testing.md)。

电脑实测（WARP）：

- `fl11probe -warp -rep -fl 11_1`：`TEST rep_levels PASS`、`TEST rep_options PASS dut fl=11_1, 8 required options true`，末行 `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1`。
- `fl11probe -warp -rep`（缺省请求 11_0）：`TEST rep_options PASS dut fl=11_0, printed only`，末行 `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_0`。
- `fl11probe -warp -rep -fmt -fl 11_1`：`fmt_bptc`、`fmt_16bpp` 与三项 `fmt_16bpp_rt*` 全 PASS，末行 `RESULT pass=9 fail=0 skip=0 exit=0 fl=11_1`。
- `fl11probe -warp -fmt`（缺省请求 11_0）：`fmt_16bpp_rt4444` 打 `NOTE` 后记 SKIP，末行 `RESULT pass=6 fail=0 skip=1 exit=0 fl=11_0`。
- 叠加：`fl11probe -warp -cs -uav -sm5 -pipe -rep -fmt -fl 11_1` 为 `RESULT pass=42 fail=0 skip=0 exit=0 fl=11_1`；`-warp -cs -uav -sm5 -pipe -rep -fl 11_1` 为 `RESULT pass=37 fail=0 skip=0 exit=0 fl=11_1`；不带这两个子命令的 `fl11probe -warp -cs -uav -sm5 -pipe` 仍是 `RESULT pass=35 fail=0 skip=0 exit=0 fl=11_0`。
- `fl11probe -warp -rep -fmt -f111 -fl 11_1`：十项 `uavs_*`、`uav64_*` 与四项第二组全 PASS，`tir_cov` 两侧各打一行 `NOTE` 说明强制采样数 2 没有运行，末行 `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`。
- `fl11probe -warp -f111 -fl 11_1`：十一项全 PASS，末行 `RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1`。
- `fl11probe -warp -f111`（缺省请求 11_0）：第一组十项、`tir_cov`、`fsc1_msaa`、`clearview` 记 SKIP，`uavonly_fsc` 运行 0/1/4/8 后 PASS，末行 `RESULT pass=3 fail=0 skip=13 exit=0 fl=11_0`。
- 叠加：`fl11probe -warp -cs -uav -sm5 -pipe` 的基线不变，仍是 `RESULT pass=35 fail=0 skip=0 exit=0 fl=11_0`；`-warp -rep -fmt -fl 11_1` 仍是 `pass=9`。
- `fl11probe.exe -warp -rep -fmt -fl 11_1` 的 x86 版同为 `RESULT pass=9 fail=0 skip=0 exit=0 fl=11_1`。
- `fl11probe.exe -warp -opt -fl 11_1`：共二十四项子测试（缺省运行二十二项，`opt_clip_ps_partial`、`opt_clip_gs_read` 只按 `-only` 运行），缺省的二十二项全 PASS，末行 `RESULT pass=24 fail=0 skip=0 exit=0 fl=11_1`（电脑 WARP 实测）。`opt_tuav_set` 的 15 个格式都与期望值和参照侧相同，`opt_tuav_opt` 有 25 个格式两边都报告 `UAV_TYPED_LOAD` 并比对通过；`opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_vp16`、`opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube`、`opt_vprt_vs`、`opt_vprt_ds`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread`、`opt_clip_tess_cp`、`opt_clip_psread1`、`opt_vp_unset` 都与期望图和参照侧逐像素相同。x86 版在十二项时为 `pass=14`，加项之后没有重测。`-opt` 不带 `-fl` 时同样请求 11_1，结果相同；`-fl 11_0` 时 `opt_sref` 记 SKIP（十二项时的结果）。
- `fl11probe.exe -warp -opt -only opt_clip_ps_partial`：两个像素着色器都与期望图、参照侧相同，末行 `RESULT pass=3 fail=0 skip=0 exit=0 fl=11_1`（电脑 WARP 实测，本机没有 D3D11 调试层）。
- `fl11probe.exe -warp -opt -only opt_clip_gs_read,opt_clip_ps_partial`：三个几何着色器、两个像素着色器都与期望图、参照侧相同，末行 `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1`（电脑 WARP 实测，本机没有 D3D11 调试层）。
- `fl11probe.exe -warp -opt -only opt_sref -fl 11_1`：只运行 `opt_sref`，末行 `RESULT pass=3 fail=0 skip=0 exit=0 fl=11_1`。
- `fl11probe.exe -warp -tile -fl 11_1`：十一项全 PASS，末行 `RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1`；`tile_caps` 的纹理块形状为 128×128×1、10 个 mip 共 28 块，缓冲块形状为 65536×1×1、2 块，两边相同，WARP 的 `packed_mips=0`（`tile_mips` 的 `NOTE` 行同值）。x86 版同为 `pass=13`。`-tile -fl 11_0` 同样十一项全 PASS，WARP 的平铺档为 1。`-opt -tile -fl 11_1` 为 `pass=24 fail=0 skip=0`。
- `fl11probe.exe -thrd -warp`（电脑 WARP）：`thrd_caps` 的两个字段为 1/0；`thrd_dc_update_box` 记 SKIP（被测侧 `DriverCommandLists=0`，运行时模拟的已知问题）；其余十一项全 PASS，末行 `RESULT pass=13 fail=0 skip=1 exit=0 fl=11_0`。
- `fl11probe.exe -thrd -luid 0x00000000:0x000126c9`（电脑 NVIDIA GeForce RTX 4070 SUPER）：`thrd_caps` 为 1/1；`thrd_dc_update_box` 在本侧运行并 PASS（参照侧 WARP 报 `DriverCommandLists=0`，只打一行 `NOTE`），十四项全 PASS，末行 `RESULT pass=14 fail=0 skip=0 exit=0 fl=11_0`。
- 不给 `-luid` 时缺省按适配器类型与"说明含 RK3588、厂商号 0x50434b52"选设备；电脑上没有这样的适配器，直接运行 `fl11probe.exe -thrd` 会打出 `no adapter selected` 并以退出码 2 结束。电脑上按 LUID 选一个适配器再运行。
- 软件屏（`-swdll <x64 产物> -tile -fl 11_1`，`RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`）：这个 x64 产物还没有上报平铺档（`TiledResourcesTier=0`），十一项都记 SKIP，细节写 `dut TiledResourcesTier=0`，末行 `pass=2 fail=0 skip=11 exit=0 fl=11_1`；接上之后按开发板结果另记。
- 软件屏（`-swdll <x64 产物> -opt -fl 11_1`，产物只有 WDDM 1.3 表，`RK_UMD_DDI=13`）：`opt_caps`、`opt_vp16`、`opt_rtidx_gs`、`opt_rtidx_cube` PASS；`opt_map_buf` 记 SKIP（软件屏的 `Map(READ)` 看不到计算 UAV 写），`opt_map_tex`、`opt_sref` 因能力位为 0 记 SKIP，`opt_tuav_set`、`opt_tuav_opt` 记 SKIP（softpipe 按指令格式读、`PIPE_FORMAT_NONE` 读不出值，只打印格式清单与位表），`opt_vprt_vs`、`opt_vprt_ds` 因 `VPandRTArrayIndexFromAnyShaderFeedingRasterizer=0` 记 SKIP，末行 `pass=6 fail=0 skip=7 exit=0 fl=11_1`。接上 2.x 表与任意阶段写下标的驱动之后这一组按开发板结果另记；上板时按本节的 SKIP 规则判。
- 电脑上的完整输出原文见 [testing.md](testing.md)。
- WARP 11_1 设备上的字段取值见 [reference.md](reference.md) 的"WARP 11_1 的取值"，格式支持位见同文件的"WARP 的格式支持位"。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/fl11probe/fl11probe_fl.h` | `-rep` 与 `-fmt` 的全部实现。`-rep`：按等级数组建设备（`rep_build_dev`）、两边的等级核对（`rep_levels_side`、`t_rep_levels`）、七类能力结构的查询与打印（`rep_options_side`）、八项判据（`t_rep_options`）。`-fmt`：纹理初值生成（`fmt_bc_fill`、`fmt_16_fill`）、采样负载（`work_fmt_load`）与比对（`t_fmt_load`）、混合与多重采样解析的负载（`work_fmt_blend`、`work_fmt_msaa`）与比对（`t_fmt_rt`）、格式支持位查询（`fmt_query_bits`、`fmt_missing_bits_str`）、期望值换算（`fmt_pack_16bpp`、`fmt_cmp_expect`）。两个子命令没有设备时整组 SKIP（`rep_skip_all`、`fmt_skip_all`） |
| `mesa/tests/fl11probe/fl11probe_f111.h` | `-f111` 两组的全部实现：等级门与十七份字节码（`t_f111_all`）、各负载（`work_f111_*`）与判据（`t_f111_*`）、建资源与绑定收尾辅助（`f111_mk_index16`、`f111_rs`、`f111_copy_slot`、`f111_draw_end`、`f111_cs_end`）；第二组的强制采样数光栅状态（`f111_mk_rs_fsc`、`f111_gate_fsc`）、多重采样纹理（`f111_mk_tex_ms`）与像素中心的几何判定（`f111_point_in_tri`、`f111_pixel_center`）；整组 SKIP 与释放字节码（`f111_skip_all`、`f111_skip_g1`、`release_f111_blobs`） |
| `mesa/tests/fl11probe/fl11probe_opt.h` | `-opt` 二十四项的全部实现：`opt_caps` 的六类能力结构查询、接口档读取与推断、字段核对（`opt_caps_side`、`t_opt_caps`、`opt_ddi_env`、`opt_ddi_infer`）；默认缓冲的映射负载（`opt_map_buf_side`、`t_opt_map_buf`）；默认纹理的映射、拷贝与采样（`opt_map_tex_side`、`t_opt_map_tex`）；模板参考值的两遍绘制（`opt_sref_side`、`t_opt_sref`、`opt_sref_expect`）；有类型 UAV 读的格式表、初值、期望值、着色器生成与读回（`opt_tuav_side`、`opt_tuav_hlsl`、`opt_tuav_init`、`opt_tuav_words`、`t_opt_tuav_set`、`t_opt_tuav_opt`）；多视口与分层渲染的资源、绘制与逐层读回（`opt_mk_array`、`opt_mk_rtv`、`opt_read_layers`、`opt_draw_side`、`opt_run_pair`、`opt_vp16_expected`、`opt_layer_expected`、`t_opt_vp16`、`t_opt_rtidx_gs`、`t_opt_rtidx_ir`、`t_opt_rtidx_cube`、`t_opt_vprt_vs`、`t_opt_vprt_ds`）；单视口写视口号与像素着色器读层号（`t_opt_vpidx_one`、`t_opt_rtidx_psread`）；裁剪距离、域着色器不写视口号与越界下标（`opt_fill_rgb`、`opt_clip_viewports`、`t_opt_clipdist`、`opt_vp16_ds_state`、`t_opt_vp16_ds`、`opt_oor_expected`、`t_opt_vprt_oor`）；剔除距离、像素着色器读裁剪距离与没设过的视口（`t_opt_culldist`、`t_opt_clip_psread`、`t_opt_vp_unset`）；裁剪距离经外壳控制点传给域着色器与像素着色器只读第二个裁剪寄存器（`opt_clip_case`、`OPT_HLSL_TESS_CP`、`t_opt_clip_tess_cp`、`OPT_HLSL_PS_CLIPREAD1`、`t_opt_clip_psread1`）；整组 SKIP（`opt_skip_all`）；设备移除后与指定项之前换新设备（`opt_dev_renew`、`opt_dev_after`、`opt_dev_fresh`） |
| `mesa/tests/fl11probe/fl11probe_tile.h` | `-tile` 十一项的全部实现：平铺档与两路接口的查询（`tile_tier`、`tile_open`、`tile_gate`）；池、平铺纹理与平铺缓冲的建立、映射与块形状查询（`tile_mk_pool`、`tile_mk_tiled_buf`、`tile_mk_tiled_tex`、`tile_mk_tiled_tex_ex`、`tile_map_run`、`tile_map_row3`、`tile_map_one`、`tile_update_run_at`、`tile_query_shape`）；固定图样（`tile_word`、`tile_fill_words`、`tile_fill_words_salt`、`tile_tex_pixel`、`tile_fill_tex`、`tile_tex_expected`、`tile_mip0_expected`）；计算着色器负载（`tile_run_buf_write`、`tile_run_buf_read`、`tile_run_tex_read`、`tile_read_words`、`tile_cs_tex_read`）与绘制辅助（`tile_mk_rtv`、`tile_mk_plain_tex`、`tile_mk_srv_mip`、`tile_mk_uav_tex`、`tile_draw3`）；前五项（`tile_caps_side`、`t_tile_caps`、`tile_map_tex2d_side`、`t_tile_map_tex2d`、`tile_map_buf_side`、`t_tile_map_buf`、`tile_copy_tiles_side`、`t_tile_copy_tiles`、`tile_copy_mappings_side`、`t_tile_copy_mappings`）；后六项（`tile_alias_side`、`t_tile_alias`、`tile_resize_side`、`t_tile_resize`、`tile_mips_side`、`t_tile_mips`、`tile_msaa4x_side`、`t_tile_msaa4x`、`tile_rt_uav_side`、`t_tile_rt_uav`、`tile_barrier_side`、`t_tile_barrier`）；整组 SKIP（`tile_skip_all`） |
| `mesa/tests/fl11probe/fl11probe_thrd.h` | `-thrd` 十二项的全部实现：能力查询与两侧的 `DriverCommandLists` 记录（`t_thrd_caps`、`g_thrd_dut_cmdlists`、`g_thrd_ref_cmdlists`）；资源、顶点缓冲、着色器与四份字节码（`thrd_mk_rt`、`thrd_mk_plain`、`thrd_mk_vb`、`thrd_gfx_mk`、`thrd_gfx_free`、`thrd_blobs_load`）；期望图与比对（`thrd_fill_image`、`thrd_tri_expected`、`thrd_cmp_image`、`thrd_cmp_pair`）；延迟上下文的绘制、状态恢复、状态继承、映射、带框更新、嵌套、查询、重用（`thrd_dc_draw_side`、`thrd_dc_restore_side`、`thrd_dc_inherit_side`、`thrd_dc_map_side`、`thrd_dc_update_box_side`、`thrd_dc_nested_side`、`thrd_dc_query_side`、`thrd_dc_reuse_side`）；多线程录制（`thrd_cell_quad`、`thrd_rec_thread`、`thrd_dc_threads_side`、`thrd_threads_expected`）；并发创建与并发释放（`thrd_crt_thread`、`thrd_create_mt_side`、`thrd_rel_thread`、`thrd_destroy_mt_side`）；整组 SKIP（`thrd_skip_all`）与分派（`t_thrd_all`） |
| `mesa/tests/fl11probe/fl11probe.c` | 入口：`-rep`、`-fmt`、`-f111`、`-opt`、`-tile`、`-thrd` 的模式变量与参数、`usage` 的说明、`main` 里的分派；适配器在整组子测试执行完之后才释放，供 `rep_levels` 另建设备用 |
| `mesa/tests/build-tests.ps1` | 三架构编译；x86 白名单里有 fl11probe |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
