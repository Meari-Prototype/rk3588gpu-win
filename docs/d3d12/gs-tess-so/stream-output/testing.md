# 流输出的测试

上级：[流输出](README.md)。做法见 [design.md](design.md)，接口见 [reference.md](reference.md)。

本文件写三部分：单测名与覆盖内容、探针 `-gts` 的六项流输出子测试，以及开发板上要核对的项与验证记录。

## 单测

单测源码在 mesa 的 `src/panfrost/d3d12/tests/`。着色器对象与管线状态用例使用假运行时与假后端，真编译用例使用 PanVK 的内部设备。

| 可执行文件 | 单测名 | 覆盖内容 |
|---|---|---|
| `d3d12_so_rules_test` | `D12-GTS-SO (rules)` | 规则头。常量与七条编译期断言；四张表用例（顶点段一条流的间隔与交错次序、几何段三条流各自的行偏移、裁剪与剔除的合并下标与跨槽拆项、层号）逐项核对缓冲、偏移、流号、目标、位置号、分量与步长；校验的二十余条拒绝（条数与步长条数越界、`RasterizedStream` 越界与不能选流、流号与缓冲槽越界、非几何段用流 1、掩码为空与高出四位与有空缺、间隔条目的掩码、寄存器不在签名里与掩码超出签名、同一流内分量重叠、五个不能捕获的系统值与标量个数、两条流写同一缓冲、被写的槽没有步长与步长为 0 与不是 4 的倍数与超过 2048、末尾偏移越过步长、每顶点字节数越过 512 与设备上限、每流字节数越过设备上限）逐个核对返回码（`E_INVALIDARG` 与 `E_NOTIMPL`）与原因字段；四条接受用例；路由的十余条（唯一句柄的三段、几何句柄里的顶点源与域源与哈希不同、多个句柄带流输出、顶点句柄而几何或域非空、域句柄而几何非空、都没有）；`RasterizedStream` 两个读法的边界值（0、3、4、`0xffffffff`） |
| `d3d12_pipeline_gfx_test` | `D12-PSO-GPSO` | 补片类型、没有外壳、域与几何段而顶点段带流输出（声明放在几何句柄里）的管线状态建成，编译收拓扑类型 4、控制点数 0（`case_untessellated_patch`）。图形管线状态收流输出。顶点源、几何源、域源的三份建成，流的表项与步长逐项核对、`so=` 与 `carrier=` 摘要、片元段的去留与光栅化流号；`RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM` 时没有片元段且 `rasterizer_discard_enable` 为真、为 1～3 时 `rasterization_stream` 取流号、为 0 时不挂；声明不合格的各条拒绝（返回码、原因串里的条目号与字段）；根签名缺一位只写原因、照建；带流输出与键匹配的库句柄同时给出时不查库、编译照走、表逐项相同（去掉这一条件时该用例报两项失败）；没有流输出的管线状态的建成行与改前逐字相同 |
| `d3d12_cmd_draw_test` | `D12-DRAW-DRAW (input assembly)` | `pfnSOSetTargets` 只存状态、不调后端；带流输出的管线状态第一次绘制时绑四个槽（未绑的传空）并带计数缓冲开始，同一状态再画只录绘制；通道将关时结束在结束通道之前、用的是开始时的计数缓冲；换成没有流输出的状态时结束在绑着色器之前、之后不开始，换回来重新绑与重新开始；活动时设目标立即结束、下一次绘制按新绑定开始；`pViews` 为空解除这一段；越出四个槽、地址不对齐、地址查不到、`BufferFilledSizeLocation` 为 0、大小越过堆末尾各写一行原因，截断后的大小到达后端 |
| `d3d12_cmd_pass_test` | `D12-RT-PASS` | 变换反馈跨渲染通道：一段在通道里画、通道关时结束并写回计数缓冲，另起一段重新绑与重新开始；「通道已开」钩子不参与流输出；「通道将关」的流输出钩子排在遮挡查询的钩子之前；列表复位把流输出状态清空 |
| `d3d12_reserved_test` | `D12-TILE-RSVD (reserved)` | 保留缓冲作流输出目标（"按地址写的两个入口"一组，层级 2）：捕获窗口与填充大小都在保留缓冲里、只有窗口在、只有填充大小在三种，槽绑稀疏缓冲与偏移，列表的写记录含这份资源一次；都在堆里不记；`SizeInBytes` 为 0 的视图槽未绑定、不记；层级 1 照绑、不记 |
| `d3d12_cmd_bundle_test` | D12-DRAW-BUNDLE (object) | `pfnSOSetTargets` 在 Bundle 上被拒（这一项不在允许清单里），直接列表上仍然收下 |
| `d3d12_query_heap_test` | `D12-CMD-TSQ (query heap)` | `SO_STATISTICS` 堆收下并建出 `Count × 16` 的内联缓冲、建堆时清零、`needs_init` 回假；`xfb_queries` 为假时回 `E_NOTIMPL` 并写对象、类型、计数与取值；四种流输出统计查询的开始、结束与解析（流号、结果大小 16、跨段累加、同一列表里两个待汇集堆的结果区推进）；命令池按种类取槽（遮挡组与变换反馈组）与两组的复位和销毁 |
| `d3d12_gfx_shader_compile_test` | `D12-GSH-COMP` | 未细分的补丁直送流输出：同一份顶点段与表配补丁列表、没有几何段时编得出（顶点段挂 `nir_xfb_info`），不带表的补丁列表回 `VK_ERROR_INITIALIZATION_FAILED`。真编译两处：顶点段的流输出表建出 `nir_xfb_info`（项逐项相同、摘要的项数与表相同、顶点段多编一份软件变体），细分四段的表施加在域段（域段挂一个输出、摘要项数为 1、顶点段不带）；同一组数据走不建 NIR 的构建函数核对丢项、NIR 已带流输出信息与裁剪个数不符两处拒绝 |
| `panvk_passthrough_gs_test` | `VK-GTS-GEOM-PASS` | 补丁列表直送流输出用的直通几何着色器：键的输入图元是补丁、控制点数 3、4、32 三种，输入与输出都是控制点数个顶点、输出点、依次搬控制点 0～N-1，带流输出，仍拆成四段并编出 |
| `d3d12_panvk_device_test` | `D12-PVK-DEV` | 内部逻辑设备启用 `transformFeedback` 与 `geometryStreams`、扩展清单含 `VK_EXT_transform_feedback`；图形能力的十一项与物理设备的属性逐项相同，未启用时全为 0；后端表的三项非空并经后端调通；空槽的 16 字节缓冲取得到 |
| `d3d12_panvk_api_test_c`、`d3d12_panvk_api_test_cpp` | `D12-PVK-API (C)`、`D12-PVK-API (C++)` | PanVK 一侧的入口：变换反馈的绑定、开始与结束（参数为空、能力没有启用、偏移不对齐各拒绝一次并写原因）；查询池收变换反馈类型、带流号的开始与结束、非流输出池的流号必须为 0 |

单测的期望值：规则头与管线状态两份的流输出表用例取自 `so_plan_expect.txt`（由脚本计算），逐项相同。

空字节码的覆盖范围如下。

| 可执行文件 | 覆盖内容 |
|---|---|
| `d3d12_shader_test` | 开发板实测的 `pShaderCode=NULL`、`Flags=0x0`，输入与输出各两项。核对私有大小、建成行、两组签名副本与探针的三条顶点流输出声明 |
| `d3d12_so_rules_test` | 几何句柄的无程序对象选顶点源或域源；顶点句柄为空、无程序对象在顶点或域句柄、几何句柄的无程序对象缺少流输出段时拒绝 |
| `d3d12_pipeline_gfx_test` | 几何句柄的无程序对象与顶点或细分管线一起建成。核对编译阶段、流输出表项与步长，日志分别写 `so=vs` 或 `so=ds`，均有 `carrier=gs-null` |
| `d3d12_gfx_shader_compile_test` | 用探针的 `gts_so_vs` 程序和三条声明真编译。摘要有两个捕获项，间隔只推进偏移，捕获偏移为 0 和 12 字节，步长为 24 字节 |

## 探针的六项子测试

探针 `d3d12probe` 的 `-gts` 组有六项流输出子测试，逐项的命令、判据与输出字段见[探针：图形](../../testing/probe-graphics/testing.md)的"`-gts` 的步骤"。摘要：

| 子测试 | 覆盖 |
|---|---|
| `gts_so_vs` | 顶点段：位置的两个分量、一个间隔与 `TEXCOORD0` 的三个分量，步长 24、填充大小 72 |
| `gts_so_gs` | 几何段按图元号的奇偶把两组输出分别写进流 0 与流 1 的两块缓冲（步长 16 与 8、填充大小 32 与 16） |
| `gts_so_append` | 360 字节缓冲的续写与放不下的第 4 个三角形；查询数出来 3、需要 4 |
| `gts_so_stats` | 三条流输出统计查询跨渲染通道累加：流 0 与流 1 的两项都是 2、流 2 为 0 |
| `gts_so_norast` | `RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`、没有像素段、渲染目标的 4096 个像素全是清除色 |
| `gts_so_ds` | 域段直接带流输出：三个域点的 `TEXCOORD0` 分量作集合等于三个单位向量，步长 16、填充大小 48 |
| `gts_patch_so` | 未细分的补丁直送流输出：拓扑类型 `PATCH`、没有外壳、域与几何段，`gts_so_vs` 的顶点段与声明，`3_CONTROL_POINT_PATCHLIST` 画 7 个顶点进 168 字节的缓冲，只写两个整补丁的 6 个顶点：填充大小 144、36 个双字与 `gts_so_vs` 的公式相同 |
| `gts_patch_so_full` | 补丁直送流输出、缓冲放不下第二个补丁：与 `gts_patch_so` 同一份管线状态，120 字节缓冲（5 个顶点），一条 `SO_STATISTICS_STREAM0` 查询里画 7 个顶点。按规范 11.8.1.2 判填充大小 72、前 3 个顶点与公式相同、其后 2 个顶点保持填充值、查询数出来 1 与需要 2（WARP 实测按补丁计）。本驱动按整补丁记账（design.md 的"整补丁记账"与"统计口径"），判据相同 |
| `gts_patch_gs` | 补丁输入的几何段带流输出（几何模块的一项，判法相同）：7 个顶点出两个三角形，填充大小 144、6 个顶点的位置与颜色逐字相同 |

- 流 0 与流 1 由这六项的端到端用例覆盖；流 2 的声明换算由规则头的单测覆盖（几何段三条流各一条签名条目的用例给出三条流的行偏移），流 3 由同一段按流号循环的代码处理，没有单独的端到端用例。
- 六项的公共部分：两块默认堆缓冲，流输出缓冲经上传源填 `0xCDCDCDCD`、填充大小写 0，`COPY_DEST → STREAM_OUT → COPY_SOURCE` 之后逐 32 位比对；根签名必须带 `D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT`，缺这一位时运行时以 `E_INVALIDARG` 拒绝建管线状态。
- 判定：`-gts -warp` 的末行为 `RESULT pass=22 fail=0 exit=0`（二十二项 `PASS`，`gts_tess_lines` 与 `gts_tess_spacing` 两项细分项按 WARP 的平台缺陷打 `SKIP`）。六项在两个架构的探针构建上都通过；构建末行 `BUILD-TESTS PASS arch=<x64 或 arm64> programs=1 warnings=0`。

## 开发板上要核对的项

1. 设 `RK_D3D12_LEVEL=11_0` 后运行 `d3d12probe.exe -gts`。两个适配器的六项流输出子测试都须 `PASS`，末行 `fail` 为 0，`removed` 为 0。探针离屏绘制并读回比对。
2. 驱动日志的启用特性含 `transformFeedback=1, geometryStreams=1`。无程序对象的建成行含 `no program`。`gts_so_vs` 的管线状态写 `so=vs`、`gts_so_ds` 写 `so=ds`，两项均写 `carrier=gs-null`。`gts_so_gs` 与 `gts_so_stats` 写 `so=gs` 与 `carrier=gs`。
3. 回归（绘制准备、通道将关的钩子与汇集着色器都改了）：`-draw` 与 `-qry` 的末行 `fail` 与本包之前的驱动包相同，`qry_occ`、`qry_binary`、`qry_span` 的计数不变。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-23 | 未生成驱动包 | 电脑（x64）：`d3d12_so_rules_test`、`d3d12_pipeline_gfx_test`、`d3d12_cmd_draw_test`、`d3d12_cmd_pass_test`、`d3d12_cmd_bundle_test`、`d3d12_query_heap_test`、`d3d12_gfx_shader_compile_test`、`d3d12_panvk_device_test`、`d3d12_panvk_api_test_c` 与 `d3d12_panvk_api_test_cpp` 全通过，末行 `PASS (0 checks failed)` 或 `RESULT PASS`。两个架构的驱动源文件 0 警告 |
| 2026-11-23 | 未生成驱动包 | 电脑（WARP，x64）：`-gts -warp` 二十项 `PASS`（含六项流输出子测试）、四项 `SKIP`（WARP 的细分缺陷），末行 `RESULT pass=20 fail=0 exit=0`，两遍一致；`-gts -core -warp` 二十四行 `SKIP reason=core_level`。六项流输出子测试在三个 NVIDIA 适配器与一个 Intel 适配器上也都 `PASS`，`judged` 与 `filled` 同 WARP |
| 2026-11-23 | 未生成驱动包 | 六项流输出子测试首轮在建管线状态时都回 `pso_hr=0x80070057`，调试层的校验信息是 `uses stream-output, but the root signature does not have the D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT flag set`；根签名加上这一位后六项全部建成。同一轮硬件适配器的 `-gts` 有十三项 `FAIL`，都在细分项（`gts_tess_spacing`、`gts_tess_cull`、`gts_tess_stats` 与 Intel 的 `gts_tess_lines`），与流输出无关 |
| 2026-11-23 | 30.0.1123.1710 | 开发板（`RK_D3D12_LEVEL=11_0 d3d12probe -gts`，两个适配器）：`gts_so_gs`、`gts_so_stats` `PASS`，建成行 `so=gs items=2 strides=16,8,0,0 rasterized=0 carrier=gs`；`gts_so_vs`、`gts_so_append`、`gts_so_norast` `FAIL reason=pso hr=0x887a0005 removed=0x887a0020`，`gts_so_ds` `SKIP reason=ds_pso`：运行时对只有顶点着色器带流输出的管线状态交来空 `pShaderCode` 的带流输出对象，驱动按参数无效拒绝（见 [platform.md](platform.md) 的"运行时的放法"）。内部设备的启用特性有 `transformFeedback=1`、`geometryStreams=1`。回归 `-qry` 8/0，`qry_occ`、`qry_binary`、`qry_span` 的读数与上一包逐项相同 |
| 2026-11-25 | 未生成驱动包 | 电脑：`gts_patch_so` 在 WARP、三个 NVIDIA 适配器与 Intel UHD Graphics 770 上都 `PASS`（`judged=36 mismatch=0 filled=144`）；`-gts -warp` 末行 `RESULT pass=25 fail=0 exit=0`。开发板上尚未运行 |
| 2026-11-25 | 未生成驱动包 | 电脑：加 `gts_patch_so_full`、`gts_patch_gs_tri` 之后，`-gts -warp` 末行 `RESULT pass=27 fail=0 exit=0`；`gts_patch_so_full` 在 WARP、三个 NVIDIA 适配器与 Intel UHD Graphics 770 上都 `PASS`，查询行都是 `written=1 needed=2`、填充 72：补丁直送流输出的 `SO_STATISTICS` 按补丁计，放不下的补丁整个丢弃。开发板上尚未运行（本驱动预期 `FAIL`，见 design.md 的已知偏差） |
| 2026-11-26 | 未生成驱动包 | 电脑（x64）：补丁直送流输出改按整补丁记账后，`panvk_passthrough_gs_test` 末行 `RESULT pass (0 failure(s))`（`test_patch_xfb_patch_accounting`：3、4、32 控制点的 pre-GS `static_count` 都是 `(1,0,0,0)`，写入顶点数 6、4、6、3 与期望相同）；`-gts -warp` 的 `gts_patch_so_full` `PASS`，末行 `RESULT pass=28 fail=0 exit=0`。本驱动上的 `gts_patch_so_full` 待开发板运行 |
