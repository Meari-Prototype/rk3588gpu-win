# 图形的测试

本文件写本模块着色器接口实现（阶段之间的 16 位输入输出、片元着色器读 varying 的指令选择、推送描述符集的上传）的单元测试、开发板判据与验证记录。设计见 [design.md](design.md)。

- 文档号：`VK-CMD-GFX`。

## 单元测试

在电脑上构建 x64 并运行 mesa 单测：

```
pwsh -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\x64
```

| 单测与用例 | 覆盖什么 |
|---|---|
| `panvk_sample_locations` 的 `test_storage_samples` | 图像实际使用的采样数（`panvk_image_storage_samples`）。真实输入是一致性测试 `unused_invalid_descriptor.write.invalid.combined_image_sampler` 创建的图像：2 倍。设备报的集合取 v10 上的三种结果（1、4；1、4、8；1、4、8、16），2 倍都取成 4 倍，取到的采样数交给 `pan_sample_pattern` 得到旋转 4 倍网格模式。7 个采样数取值逐个核对：在集合里不变，不在时取更大的最小一个，没有更大的不变 |
| `panvk_godot_spv` 的 `test_corrupt_spirv_returns_null` | 被写坏的 SPIR-V 按驱动的选项（`panvk_spirv_options_base`）解析，返回空指针，进程不终止。输入取开发板存下的两份真实 SPIR-V，按开发板实测的两种形态写坏：第 4080 字节起 4096 字节换成另一条缓存记录的开头（第二个字是 `0x40D43EF1`）；第 8176 字节起 4096 字节每 4 字节换成 `0x616F4C70`（ASCII `pLoa`）。选项不带 `skip_os_break_in_debug_build` 时，这项单测的进程以 `0x80000003` 终止 |
| `panvk_nir_lower_poly` 的 `test_io16_route` | 各阶段与变体放宽哪一侧（`panvk_io16_route_get`），rast 段各槽的分量类型（`panvk_io16_rast_src_type`） |
| `panvk_nir_lower_poly` 的 `test_io16_vs` | 顶点着色器写 16 位浮点输出：软件变体降低后没有输出写、没有 16 位全局写；硬件变体的输出保持 16 位；两个变体都按 v10 编译 |
| `panvk_nir_lower_poly` 的 `run_io16_gs_case` | 几何着色器写 16 位浮点输出、读写 16 位整数四分量向量：主 GS 没有 16 位全局读写；rast 段把 `VAR2` 写成 16 位、类型为 `float16` 或 `uint16`，位置保持 `float32`；四段都按 v10 编译 |
| `panvk_nir_lower_poly` 的 `test_io16_tess` | 外壳着色器逐顶点读写 16 位整数：降低后没有 16 位全局读写；域着色器的硬件变体从外壳输出缓冲按 32 位读、输出保持 16 位；软件变体没有 16 位全局读写；都按 v10 编译 |
| `panvk_nir_lower_poly` 的 `test_io16_slots` | 顶点着色器硬件变体的 varying 输出表 → 内部几何着色器的"16 位槽"掩码（`panvk_io16_slots_from_varyings`）。输入真实 SPIR-V：写 `f16vec4`（location 0）、写 `i16vec2`（location 1）与写 f16 标量（location 2）三个顶点着色器，核对表里的格式（`R16G16B16A16_FLOAT`、`R16G16_FLOAT`、`R16_FLOAT`）与掩码的两个位图 `slots`、`float_slots`：varying 表把 16 位一律记成浮点格式，写 `i16vec2` 的那份计算出的两个位图与写 `f16vec4` 的相同 |
| `panvk_passthrough_gs` 的 `test_io16`、`panvk_polygon_mode_gs` 的 `test_io16` | 两种内部几何着色器对 16 位槽按 16 位读写：格式照 varying 表取 `VAR0`（`R16G16B16A16_FLOAT`）与 `VAR1`（`R16G16_FLOAT`，16 位整数输入在表里同样记成浮点），`slots` 与 `float_slots` 是同一组槽；两个槽的读、写位宽都是 16、写类型都是 `float16`（这条路上不产生 `uint16`），`VAR2` 与位置仍是 32 位；走 `panvk_nir_lower_gs` 之后 rast 段把这两个槽收窄回 16 位、`VAR2` 写 `float32`；键带与不带掩码时哈希与比较都不同 |
| `panvk_nir_lower_poly` 的 `test_io16_fs_layout` | rast 段写 16 位槽的字节数与片元着色器读同一个槽的字节数相等：片元着色器读 `VAR0` 的 `f16vec4` 写一个颜色，varying 输入表是 `R16G16B16A16_FLOAT`（8 字节），`panvk_io16_rast_src_type` 对同一个槽给出 `float16`，四个分量也是 8 字节 |
| `panvk_nir_lower_poly` 的 `test_io16_variant_table` | 绘制时掩码的扫表规则：按开发板实测的那张表形状（v9+ 的 `output_count` 为 1、下标 0 是位置的 32 位项、`VAR0` 的 `R16G16B16A16_FLOAT` 在下标 1）调 `panvk_io16_slots_from_varyings`，扫整张表时 `VAR0` 进掩码、位置不进；按 `[0, output_count)` 扫得空掩码，与开发板实测的诊断行（`16-bit slot mask 0x0 (float16 0x0) out of 1 varying outputs`）一致 |
| `panvk_nir_lower_poly` 的 `test_io16_internal_gs_mask` | 掩码的整条链：`io16_vs_f16vec4_spv` 的顶点着色器变体按驱动次序编一遍（先收 `outputs_written` 再降 I/O，硬件变体做后处理，替身 sysval、顶点号与 push 常量），编译后的 varying 输出表与开发板实测逐项一致（计数 1、下标 0 是位置、下标 1 是 `VAR0` 的 `R16G16B16A16_FLOAT`）；掩码交给两种内部几何着色器的键，走 `panvk_nir_lower_gs`，rast 段把 `VAR0` 写成 4 × 16 位 `float16`，编译后的 rast 表该槽 8 字节；同一组图元、输出位按空掩码填键的哈希与开发板实测一致（`0xcf48e479`、`0x61b3be61`），按修好的掩码填键哈希不同；对照组（输出全 32 位的真实顶点着色器）掩码为空 |
| `panvk_viewport_array` 的 `test_ld_var_buf_imm_fits` | 8 个固定槽时 `VAR1`、`VAR9` 的字节偏移（144、272，开发板实测）；`float[8]` 排到 `VAR9` 时不用 `LD_VAR_BUF_IMM`，`vec4` 时用；16 槽与 17 槽的边界；没有固定槽与不读一般 varying 的情形 |
| `panvk_draw_set_mask` | 一次绘制要上传的推送描述符集（`panvk_draw_push_set_mask`），接上资源表项的检查（`panvk_resource_table_entry_calc`）。开发板失败的形状：顶点着色器的软件变体独用推送集 0，直通几何着色器的四段与片元都不读描述符，集 0 要上传、软件变体的表项合法；只取硬件顶点阶段、片元与几何、外壳、域硬件变体时，表项状态是 `INVALID_ADDRESS`（值 2），与开发板日志相同。另核对应用几何着色器、细分与普通绘制的并集 |
| `panvk_ia_target` | 输入附件读的目标（`panvk_input_attachment_static_target`）。附件数未知、恒等映射、深度与模板不带下标：下标 0 是深度模板附件，1～8 是颜色附件 0～7，9、10 不是附件；附件数未知、深度下标 0：下标 1 是深度模板附件；附件数 2、`color_map = {1, UNUSED, …}`：下标 2 是颜色附件 0，下标 1、3 不是附件；附件数 8 与 3 的边界。真实输入是深度范围测试序言给的映射（开发板上 `d3d12probe -dbt` 的深度范围用例走它）：下标 0 是深度模板附件。越界保护：映射后紧跟哨兵字节，哨兵放 8、9（加 1 等于下标 9、10），下标 9、10 仍不是附件；判定以 `color_attachment_count`（0xff）作上界时这两项分别得 `0xb`、`0xc`，即读到了映射以外的字节 |
| `panvk_tiler_oom` | tiler OOM 异常处理程序（增量渲染）。用驱动的 `cs_emit_tiler_oom_handler` 在主机内存里生成处理程序，命令流求值器（`tests/panvk_cs_eval.h`）逐条执行。三十二个变体（有无命令流追踪 × 有无深度模板扩展 × 1～8 个渲染目标）都放得进一格 2048 字节，返回的长度之后没有指令。开发板的输入：无附件通道 256 层（0 个颜色附件按 1 个渲染目标、无深度模板扩展），32 个平铺器描述符；首次处理时已分块到第 0、20、31 个描述符，同一次绘制的第二次处理时第 20～27 个已分块；另有单层通道与两个渲染目标加深度模板扩展（指针标记 7）。每次 `RUN_FRAGMENT` 核对：`FBD_POINTER` 是暂存描述符地址加标记；已分块的层 Tiler 是本层的平铺器描述符，未分块的层是 0；含首发顶点的第 11 字与本层的普通描述符相同；其余各字（帧缓冲、深度模板扩展、各渲染目标）与当前一轮的增量渲染描述符数组里本层的那一份相同。片元作业 256 次、`FINISH_FRAGMENT` 32 次，处理之后描述符清零、计数加一、改过的寄存器复原，三组增量渲染描述符与普通描述符没有被改写。稀疏的多视图掩码 `0x8201`（视图 0、9、15）两个用例：片元作业 3 次、`FINISH_FRAGMENT` 2 次，第 n 份的 Tiler 是第 n 个启用视图所在的平铺器描述符。不判 Tiler 时未分块的层报错；按 `cs_function_end` 报的长度执行时 16 个暂存寄存器不能复原。`bin-ptr-budget` 一项核对分块指针表的预算（`panvk_csf_tiler_bin_ptr_budget`）：开发板层数扫描的 17 组在原来的预算（整个堆块给一层的表）下，按"表不跨块、按每个分块 16 字节计"推出的通过与失败、通过各组堆增长到的块数与实测逐组相同；新预算下这 17 组与 `256x16384` 每个描述符的表都放得进一块，全部描述符的表不超过 64 块，实测通过的各组掩码不变。带诊断记录的变体（`PANVK_DEBUG=tiler_oom_diag`）同样三十二个都放得进一格（最大的一个 1040 字节）；诊断缓冲是 64 轮的环加通道末尾 64 格的小环，写满之后回绕覆盖最旧的一轮。带诊断的六个用例（256 层首次处理、同一次绘制的第二次处理、环写到一半、单层通道、两个渲染目标加深度模板扩展、连续 70 轮）除上面各项外另核对：当次处理的记录的轮次、描述符个数、首地址与轮序号，每个描述符入口处的三个值与交还之前的两个值等于描述符当时的内容，四个 GPU 时间戳按命令流的先后递增（求值器的 `TIMESTAMP` 每执行一条指令加一），其余各轮的记录不变，剩余格数、轮序号与写指针前进正确；连续 70 轮时回绕之后的 64 轮是最新的 64 轮、最旧的 6 轮被覆盖。`diag-order` 核对按轮序号排序、取第 k 新的一轮、通道末尾小环的排序与最短等待（`min_ir_wait_us`）的算法与相对偏移；`diag-summary` 核对汇总函数对三种读数（有多边形列表却没有完成块、停在同一个描述符、逐轮推进）给出的计数。交接次序（`enum panvk_tiler_oom_order`）：三种次序乘上面六十四个变体都放得进一格（`variant-sizes/<次序>`），各用例三种次序都跑（用例名后缀 `/b`、`/a`、`/old`），求值器打开 `sync_events`，按执行的先后核对装载、存储、等待与缓存失效：三种次序每条 `FINISH_FRAGMENT` 交还的首尾块（First/Last Heap Chunk 两个寄存器）等于处理之前该描述符的两个完成块指针，交接循环装载一个描述符的字 10～13 之后、等 LS 之前不写这个描述符（求值器当场装载，测不出 LS 单元对同一地址先读后写的先后，所以按指令次序核对）；缺省的 b 每条 `FINISH_FRAGMENT` 发出时它交还的描述符的字 0～1、10～13 已是 0，写 0 之后依次见到等 LS、`OTHER_INVALIDATE`、等 `IMM_FLUSH`，失效共描述符个数加一次；a 与 b 循环之后那次失效紧跟在等 LS 之后、对平铺器描述符的存储都已等过；old 循环之后的失效之前不等存储。`a-is-old-plus-wait` 核对 a 的六十四个变体去掉循环之后失效紧前的那条等 LS 之后与 old 逐字相同。`old-golden` 核对 old 的六十四个变体与改前生成的指令逐条相同（`tests/panvk_tiler_oom_golden.h`：字节数与指令字的散列，开发板的两个变体另比逐条指令字；`panvk_tiler_oom_test --dump-old-golden` 重新生成表；表另用改前的处理程序交叉核对过，办法写在表的文件头） |

`test_io16_*` 的着色器分两种来源。原文取自一致性测试 `dEQP-VK.spirv_assembly.instruction.graphics.16bit_storage.input_output_*`：开发板运行这几条用例时写出的 qpa 日志里有各阶段的 SPIR-V 汇编，未改动地存为 `src/panfrost/vulkan/tests/poly_shaders/` 下的 `io16_vs_f16.spvasm`、`io16_gs_f16.spvasm`、`io16_gs_i16vec4.spvasm`、`io16_tcs_i16.spvasm`、`io16_tes_i16.spvasm`。另两份 `io16_vs_f16vec4.spvasm` 与 `io16_vs_i16vec2.spvasm` 是同形状的最小汇编：一致性测试有 16 位向量输出的用例，这两份按同一形状手写，只保留位置与一个 16 位向量输出，来历写在各自文件开头。七份文件的汇编命令都写在文件开头。单测先按 Vulkan 运行库的次序内联函数、去掉初值（`spirv_to_nir_vk_for_test`），再按驱动的次序降低。

当 `panvk_nir_widen_io16` 不放宽时，`test_io16_vs` 在 `poly_nir_lower_gs.c` 的 `lower_vs_before_gs` 断言中止，退出码 `0xC0000409`，与开发板上一致性测试的崩溃相同。

## 开发板测试

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

### 工具与做法

- 测试程序：开发板的 `deqp-vk.exe`（vulkan-cts-1.4.4.2）。经 ssh 运行，没有桌面，不显示画面。
- 分清真崩溃时，每条用例单独起一个 `deqp-vk.exe` 进程。进程中途退出时，只有这一条记崩溃，不连带同批的其它用例。
- 成批运行时，用开发板的运行器 `C:\cts\run-deqp-vk.ps1`，参数 `-Jobs 1`。
- 换用自己编的驱动：进程设 `VK_DRIVER_FILES` 指向自己的驱动清单，并以中完整性级别启动，做法见[管线统计查询的排障](../../gs-tess-so/pipeline-stats/troubleshooting.md)。
- 崩溃点：在 `cdb` 下运行这一条用例，进程停下时打印调用栈。驱动的 PDB 放在 DLL 旁边，调用栈带源文件与行号。
- 一次只运行一个 `deqp-vk.exe` 进程。当两个进程同时运行时，一个进程的设备丢失会让另一个进程同时设备丢失，结果分不清是哪条用例引起的（开发板实测：两条 `float16.logical.*_vector_geom` 同时 `DeviceLost`，单独运行都通过）。

### 判据

| 内容 | 组 | 用例 | 判据 |
|---|---|---|---|
| 16 位输入输出与 varying 读法 | 第 1 组 | 三分之一抽样里 `spirv_assembly.instruction.graphics` 的 214 条崩溃与 1 条失败：`16bit_storage.input_output_*` 205 条、`float16.logical*` 的向量几何用例 9 条、`variable_init.output.floatarray` 1 条 | 全部 `Pass` 或 `NotSupported` |
| 16 位输入输出与 varying 读法 | 第 2 组 | 三分之一抽样里 `spirv_assembly.instruction.graphics.16bit_storage.*` 与 `float16.*` 的全部用例 | 与抽样的结果逐条对比，没有新的失败 |
| 推送描述符集的上传 | 第 1 组 | 三分之一抽样里推送描述符、顶点阶段的 204 条失败：`robustness.image_robustness.push.notemplate.*.vert` 198 条、`robustness.pipeline_robustness.image_robustness.push.*.vert*` 6 条 | 全部 `Pass` |
| 16 位 varying 的两种内部几何着色器 | `vkgfx` | `io16poly`（`VK_POLYGON_MODE_LINE`）与 `io16store`（写内存的顶点着色器）两条都要 `PASS`；设备没有 `storageInputOutput16`、`fillModeNonSolid` 或 `vertexPipelineStoresAndAtomics` 时记 `SKIP` 与原因 | 两条都 `PASS`（`SKIP` 时写明设备报缺哪一样） |
| 多层无附件通道的增量渲染 | `vkgfx`；`RK_D3D12_VERBOSE=1 d3d12probe -rplayers` | `noattach-layers-256` 一条 `PASS`（每层计数 256，`layers_hit=256/256`）；`d3d12probe -rplayers` 末行 `RESULT pass=4 fail=0`，`rpl_layered_256` 两个适配器 `removed=0x00000000`、`layers_hit=256/256`、`mismatch_layers=0`；两项运行期间内核日志没有 `unhandled page fault` 与 `CS_FATAL`，`heap: … not grown` 行可以出现（堆用满后由增量渲染接住），记录行数。设备缺本项要的能力时 `SKIP`。本项在开发板上尚未通过：堆用满之后增量渲染反复进行，提交超时，设备移除（[排障](troubleshooting.md)第 1 节）。分块停在第 1 个平铺器描述符上，修法要先按下面"按层数与边长的取证"取一次读数。每层计数为 0 或偏少而设备没有移除时，说明"多边形列表为 0 即未分块"的推断不成立（守卫丢掉了图元） |
| 16 位输入输出与 varying 读法 | 重新运行第 1 组 | 上表 16 位输入输出的 215 条 | 全部 `Pass` 或 `NotSupported` |
| 推送描述符集的上传 | 重新运行第 1 组 | 上表推送描述符的 204 条 | 全部 `Pass` |
| 推送描述符集的上传 | 第 2 组 | 三分之一抽样里 `robustness.image_robustness.*`、`robustness.pipeline_robustness.*` 与 `pipeline.*push_descriptor*` 的全部用例 | 与抽样的结果逐条对比，没有新的失败 |
| 带偏移的采样在三种寻址方式下取到的纹素 | `vkgfx --texoff-mirror` | `texoff-mirror` 一项，说明见[图形测试程序 › vkgfx 的 texoff-mirror](../../../testing/board/graphics-probes/README.md#vkgfx-的-texoff-mirror) | `repeat` 与 `clamp_to_edge` 两行 `0 of 640 wrong`；`mirrored_repeat` 一行的不符只出现在 `\|off\| >= 4` 一栏（见下文"已知问题"） |

逐条对比时，先核对抽样运行时装的驱动与本次的驱动报出的能力是否相同。能力不同时，`NotSupported` 与其它结果之间的变化不算新的失败，要用现装的驱动单独运行几条作对照。

### `vkgfx` 的 `io16poly` / `io16store`

`vkgfx` 是离屏图形管线验证程序（`mesa/tests/vkgfx/`），只在离屏目标上画，不开窗口、不闪烁。第 7 项的两条子测试：

- 着色器：`vert_f16` 写 `f16vec4` 输出（location 0，四个分量 1.0、0.0、0.5、1.0），`frag_f16` 把四个分量各写进颜色的一路；`vert_f16_store` 与 `vert_f16` 只差一条存储缓冲的写。
- `io16poly`：管线 `polygonMode = VK_POLYGON_MODE_LINE`，触发内部多边形模式几何着色器。线只画三条边，期望色只判"画到的像素"：清屏色以外的像素必须是 `(255, 0, 128, 255)`（容差 ±1），并要求画到的像素不少于总数的千分之五。
- `io16store`：管线 `polygonMode = VK_POLYGON_MODE_FILL`，顶点着色器写存储缓冲（应用打开 `vertexPipelineStoresAndAtomics`），触发内部直通几何着色器。按三角形几何判内外，内部必须是期望色。
- 读回的四个分量都要对：驱动按 32 位搬 16 位向量时，分量 0 碰巧还对，分量 1 起读到错位的半字，两条子测试都会失败。
- 失败时打印第一个不符像素的坐标、期望与实际四个通道，以及哪几路分量不符，格式是 `  <子测试>: first wrong px (i,j): got r,g,b,a want r,g,b,a; differing channels R,G,B`（`vkgfx.c` 的 `verify_io16`，行首两个空格）。像素数只说明错多少，分量的组合说明错在哪一路。`-v` 另打印整幅判定分布图（`' '` 不判、`'.'` 对、`'#'` 错）。

读回的颜色能分开的几种错法。`f16vec4` 的四个分量是 1.0、0.0、0.5、1.0；驱动按位零扩展放宽（`panvk_nir_lower_poly.c` 的 `widen_io16`）。rast 段没有把槽收窄回 16 位时，顶点输出缓冲里的四个 32 位字是 `0x00003C00`、`0x00000000`、`0x00003800`、`0x00003C00`，片元着色器读这个槽只取前 8 字节，即四个半字：

| 读回 | 说明 |
|---|---|
| `(255, 0, 128, 255)` | 正确 |
| `(255, 0, 0, 0)` | rast 段把槽按放宽后的 32 位写了、没有收窄回 16 位，片元着色器按 F16 读到前四个半字 `0x3C00`、`0x0000`、`0x0000`、`0x0000`，即 1.0、0.0、0.0、0.0。不符的通道是 B、A：分量 0 碰巧还对，与上一条说的是一件事 |
| `(0, 0, 0, 0)` | 片元着色器读到的槽里是 0：内部几何着色器没有写这个槽（掩码为空或槽号不一致）。`frag_f16` 是 `out_c = vec4(in_f16)`，alpha 也来自 varying，A 同样是 0；没有写的 varying 内容是不确定的旧值 |
| 只有某几路不对 | 某个分量写到了别的字节，或者该槽的收窄只覆盖了一部分分量 |

覆盖到几何、颜色全错而几何正确（外部像素是清屏色）时，说明问题只在 varying 的传递，不在顶点的位置或图元的装配。`io16store` 的判定像素里三角形内部正好 1,830 个（`s = 64`），内部全错即 1,830 个。
- 设备缺 `storageInputOutput16`、`fillModeNonSolid` 或 `vertexPipelineStoresAndAtomics` 时打 `TEST … SKIP (needs …)`，不计入通过数。

### `vkgfx` 的 `noattach-layers-256`

- 通道：动态渲染（`vkCmdBeginRendering`），`VkRenderingInfo.layerCount` 为 256，0 个颜色附件，没有深度模板；渲染区域 16384×16384，视口与裁剪框 16×16。
- 绘制：`vkCmdDraw(6, 256)`。顶点着色器 `vert_layer` 用 `gl_VertexIndex` 取内置的六个顶点（两个三角形盖满视口），写 `gl_Layer = gl_InstanceIndex`，并把实例号作平面插值的属性交给片元段；片元着色器 `frag_layer_count` 对存储缓冲里本层的计数原子加一。
- 期望：每层 256（16×16 个像素，两个三角形按左上规则各像素恰好一次），256 层都有计数。结果行写出不符的层数、第一个不符的层与它的计数、最小与最大计数。
- 能力：Vulkan 1.3 的实例与设备（`dynamicRendering`）、Vulkan 1.2 的 `shaderOutputLayer`、`fragmentStoresAndAtomics`、`maxFramebufferLayers` 不小于 256、`maxFramebufferWidth/Height` 不小于 16384。缺一项打 `TEST noattach-layers-256 SKIP (needs …)`，写出缺的项。
- 本项单独建一台逻辑设备，只启用上面几项，排在其它各项之后：设备丢失只记本项 `FAIL`（写出调用与 `VkResult`），不影响已经得出的结果。
- 平铺器为每层建分块指针表，16384×16384 的多层通道会用满 PanVK 的平铺器堆，堆用满之后走增量渲染（[设计](design.md)的"多层通道的增量渲染"）；本项核对这时每层的计数仍然正确、设备不丢失。
- `--na <层数>x<边长>`（可重复，至多 64 组）：不运行 256 层、16384×16384 的缺省一组，改为按给出的次序各运行一组，层数 1～256（实例数等于层数）、渲染区域边长 16～16384，每组单独建设备，各打一行 `TEST noattach-<层数>x<边长> …`，只核对前 <层数> 项计数。取值不合法时打用法，退出码 64。用途见下面"按层数与边长的取证"。
- 画面：没有图像，不上屏，结果只在存储缓冲里。

### 增量渲染的取证

用途：`noattach-layers-256` 或 `d3d12probe -rplayers` 的 `rpl_layered_256` 设备移除时，取一次记录，判定分块停在哪个平铺器描述符、每轮交还的块全不全（已有的读数与结论见[排障](troubleshooting.md)第 1 节）。一次上板，两条命令，各运行数秒：

```
set PANVK_DEBUG=tiler_oom_diag
vkgfx.exe > vkgfx-diag.txt 2>&1
set RK_D3D12_VERBOSE=1
d3d12probe.exe -rplayers > rpl-diag.txt 2>&1
```

- 用户态的记录写在标准错误（`mesa_logi`），随上面的重定向进同一个文件。
  - 建队列时一行 `panvk: tiler OOM diag enabled on queue …`：开关已生效。没有这一行时，进程没有读到环境变量。
  - 拆队列时按轮序号从旧到新每轮一行 `panvk: tiler OOM diag: queue … round <r> of <n>: …`，最旧的 4 轮与最新一轮另有 `… round <r> td <i>: entry …` 各行。缓冲放 64 轮，增量渲染超过 64 次时只留最新的 64 轮。设备移除之后程序仍要销毁设备，记录才会写出。
  - 每轮另有一行 `X-ISS-VK-CMD-GFX-T560 oomdiag round=<轮序号> t_entry=<…> t_ir_issue=<…> t_ir_done=<…> t_release=<…> td0 pl=0x<…> top=0x<…> bottom=0x<…>`：四个 GPU 时间戳依次是进入处理程序、片元作业发出（多层通道是最后一层）、等完片元作业、交还块之后；`td0` 是第一个已分块描述符的多边形列表与完成块首尾。轮序号从 1 起，是这条片元子队列的增量渲染总次数。
  - 通道末尾（发生过增量渲染的通道最后一遍片元作业）每格一行 `X-ISS-VK-CMD-GFX-T560 oomdiag last round=<最近一轮的轮序号> t_last_issue=<…> t_last_done=<…>`，小环 64 格。
  - 最后一行 `X-ISS-VK-CMD-GFX-T560 oomdiag min_ir_wait_us=<微秒> rounds=<轮数> freq=<计数器频率>`：各轮从片元作业发出到等完的最短间隔，按 `freq` 换成微秒。
- 内核日志取两个程序运行期间的全部 `heap:`、`sched:`、`tdr:`、`ddi:` 行，其中每次被拒一行 `heap: vm … heap … refusal #<n>, <ms> ms after the previous one: …`（'D' 级，内核日志的级别要包含 'D'）。
- 读法：每轮一行的 `at entry <a> with a polygon list (first <f>, last <l>)` 是进入处理程序时多边形列表不为 0 的描述符数与其中最前、最后一个的序号（没有时为 -1）；`<b> with completed chunks` 是有完成块的描述符数；`<w> with a polygon list but no completed chunks` 是已分块而没有可交还的块的描述符数；`before release <d> with completed chunks` 是 `FINISH_FRAGMENT` 实际取得完成块的描述符数。
  - `<w>` 大于 0 或 `<d>` 小于 `<b>`：有块交还不了。
  - 各轮有完成块的始终是同一个描述符（`td <i>` 行的序号不变）：分块停在这个描述符上。
  - `last` 逐轮增大：分块在向后面的描述符推进。
  - 内核被拒行的间隔逐次缩短：可用的块一轮比一轮少。
  - 时间戳与内核同一个计数器：内核的 `vm: unhandled page fault …; gpu timestamp <ticks>` 与 `pushtrace` 各行在 `PushTrace = 1` 时写出（[页错误的测试](../../../kmd/recovery/page-faults/testing.md) 2.5 节）。页错误的时间戳落在某一轮的 `t_ir_issue`～`t_ir_done` 之间，是增量渲染的片元作业出的错；落在 `last` 一格的两值之间，是通道末尾那一遍出的错。`min_ir_wait_us` 小于 50 说明有一轮的等待没有盖住片元作业。
- 可选的对照（同一次上板再运行一遍）：`PAN_WDDM_COHERENCY_DIAG=desc_uncached` 与 `PANVK_DEBUG=tiler_oom_diag` 同时设置。描述符内存改为 GPU 一侧不经缓存；两次的记录不同，说明处理程序读到的描述符受 GPU 缓存影响。
- 诊断只多写一块缓冲，不改变处理程序的其余行为；带开关时用例的通过与否应与不带时相同。

### 按层数与边长的判据

用途：核对"一个平铺器描述符的分块指针表放得进一个堆块"（[排障](troubleshooting.md)第 1 节的"原因"与"修法"）。下面 17 组加 `256x16384` 每组都应当是 `TEST noattach-<层数>x<边长> PASS  (… layers_hit=<n>/<n> …)`。内核日志里有没有 `heap: … not grown (chunk limit reached)` 只作读数记录：`256x16384` 的表占 16 块，图元数据把堆用满时走增量渲染，仍应当通过。预算不计入描述符层数的驱动上，`6x16384`、`7x16384`、`8x16384`、`16x16384`、`8x8192`、`8x4096`、`256x4096`、`256x8192` 与 `256x16384` 失败（`VK_ERROR_DEVICE_LOST`，堆取到 64 块，第 1 个描述符 `polygon_list 0x0`），其余通过；这一组读数是"原因"一节的依据。一次上板，每组一个进程，失败的组各约 4 秒，18 组约 2 分钟：

```
set PANVK_DEBUG=tiler_oom_diag
for %c in (1x16384 2x16384 3x16384 4x16384 5x16384 6x16384 7x16384 8x16384 8x8192 8x4096 8x2048 8x1024 16x16384 256x1024 256x2048 256x4096 256x8192 256x16384) do vkgfx.exe --na %c >> na-scan.txt 2>&1
```

要取的行：

- 探针输出里每组一行 `TEST noattach-<层数>x<边长> PASS  (… layers_hit=<n>/<n>, submit+wait … ms)` 或 `TEST noattach-<层数>x<边长> FAIL  (… VK_ERROR_DEVICE_LOST …)`；失败的组另有 `panvk: tiler OOM diag: queue … round 0 of <n>: …` 与 `… round 0 td <i>: entry polygon_list … top … bottom …` 各行。
- 内核日志里每组一段（按 `heap: vm … heap 1 created` 分段，次序与命令相同）：最后一行 `heap: … grew to <n> chunks`（没有这一行即停在初始的 2 块）、有没有 `heap: … not grown (chunk limit reached)`、`heap: … destroyed after <n> refused grow request(s)`。成功的组也要记下最大块数。
- 通过的组里堆增长到的块数可以按"原因"一节的两条规则计算（例如 `256x1024` 是 3 块，`256x2048` 是 16 块），与计算的块数不同时先核对层级掩码。

### 已知问题

#### 带偏移的采样加 `MIRRORED_REPEAT`：硬件限制

- 现象：`dEQP-VK.glsl.texture_functions` 下名字带 `offset` 的各组（`textureoffset`、`textureprojoffset`、`texturelodoffset`、`texturegradoffset`、`textureprojlodoffset`、`textureprojgradoffset` 与各自的 `_pcoffset`）里，`mirrored_repeat` 一档失败，原文 `Image comparison failed` 或 `Image mismatch`。同一批用例换成 `clamp_to_edge`、`clamp_to_border`、`repeat`、`mirrored` 四档都通过（开发板实测：三分之一抽样里这四档各 236～239 条通过、0 条失败，`mirrored_repeat` 失败 171 条）。
- 原因：这是 Mali 硬件的限制，不是驱动的错，也不是用例的错。一致性测试的豁免表里有 Arm 登记的一项，说明是：受影响的设备在采样器寻址方式为 `VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT`、偏移的绝对值不小于图像尺寸时，取纹素不正确；设备表含 Mali-G610 的产品号 `0xa8670000`，用例表 504 条 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/mustpass/main/waivers.xml:443-974]。开发板上失败的用例都在这 504 条内。
- 用例的输入正好落在这个条件里：带偏移的用例用 4 个纹素宽的纹理，偏移只取 −8 与 7 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/shaderrender/vktShaderRenderTextureFunctionTests.cpp:4689-4807、:5290-5377]。
- `mirrored_repeat` 一档里通过的用例不说明硬件在这些用例上正确：宽 4 的纹理在镜像重复下周期是 8，偏移 −8 加与不加取到同一个纹素。只沿一维带偏移 −8 的 1D 用例因此通过，偏移含 7 的用例全部失败（开发板实测）。`texelfetchoffset` 各组不经过寻址方式，全部通过。
- 驱动的做法与上游 PanVK 相同：采样器描述符的寻址方式写 `MALI_WRAP_MODE_MIRRORED_REPEAT`（`panvk_vX_sampler.c` 的 `panvk_translate_sampler_address_mode`），偏移经纹理指令的偏移寄存器交给硬件（`bifrost_compile.c` 的 `bi_emit_valhall_offsets`），回卷由硬件做。
- 驱动不补正。补正要在着色器里把偏移折进坐标（坐标加上"偏移 ÷ 所选 mip 级在该维的尺寸"，再不带偏移采样），而寻址方式属于采样器，绘制时才知道：着色器要在运行时读采样器描述符再分支，隐式 LOD 与三线性过滤下还要先算 LOD、分两级采样。受影响的只有偏移的绝对值不小于纹理尺寸的采样。
- 豁免表在开发板的运行里不会自动生效：框架按 `deviceID` 整数相等比较 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuWaiverUtil.cpp:464-467]，本驱动报的 `deviceID` 是完整的 GPU 标识 `0xa8670005`（开发板实测，结果文件的 `#sessionInfo deviceID` 一行），豁免表里是 `0xa8670000`。给 `deqp-vk` 传 `--deqp-waiver-file` 也不命中。统计结果时，把豁免表这一项的 504 条按已知问题归类。
- 探针：`vkgfx --texoff-mirror` 打印硬件在三种寻址方式下实际取到的纹素下标，见上表与[图形测试程序 › vkgfx 的 texoff-mirror](../../../testing/board/graphics-probes/README.md#vkgfx-的-texoff-mirror)。

#### 并行运行时着色器缓存文件被写坏

- 现象：几个 `deqp-vk.exe` 并行运行时，个别用例在创建管线时解析 SPIR-V 失败。开发板实测两次：`SPIR-V id 1087651569 is out-of-bounds`，`4076 bytes into the SPIR-V binary`（`pipeline.fast_linked_library.multisample.multisampled_render_to_single_sampled.basic.*.16x.ds_resolve_max.sub_framebuffer`）；`SPIR-V id 1634684016 is out-of-bounds`，`8172 bytes into the SPIR-V binary`（`tessellation.tess_io.max_in_out.with_i64.permutation_2.tcs_vert_writes_reads_tes_reads`）。两条用例单独运行都通过。
- 原因在测试工具，不在驱动 [推断]。一致性测试把编译好的 SPIR-V 存进工作目录下的 `shadercache.bin`，下次遇到同一份源码时读回。这个文件的索引与互斥都在进程内，每条记录以追加方式写入，写之前自己记下文件末尾的偏移 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:422-425、:634-654]。进程启动时还会把文件截成空 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:432-438]。几个进程共用一个文件时，一个进程的记录会被另一个进程写的块盖住。读回时只校验记录头的哈希与记录尾的源码文本 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:516-541]，中间被盖住的 SPIR-V 校验不出来。
- 依据：两条用例崩溃时用到的着色器在结果文件里都标着 `Loaded from cache`。出错的指令在第 4076 与 8172 字节，它的操作数从第 4080 与 8176 字节起，加上 16 字节的记录头正好是 4096 与 8192，即文件的 4096 字节写入块的边界。`1634684016` 是 `0x616F4C70`，按小端是 ASCII `pLoa`，是记录尾部的源码文本。
- 处理：运行脚本 `tools/cts/run-deqp-vk.ps1` 给每个并行进程一个自己的缓存文件（`--deqp-shadercache-filename`，取 `shadercache\j<n>.bin`）。开发板上按这个做法运行之后，`.err` 里没有再出现 `SPIR-V parsing FAILED`，见[一致性测试的验证记录](../../../testing/conformance/cts/testing.md#验证记录)。
- 驱动一侧：收到不合法的 SPIR-V 时创建管线的调用返回错误，进程不终止（见 [design.md](design.md) 的"SPIR-V 解析失败"）。带这项处理的驱动上，同样的情形表现为这一条用例失败，同一批后面的用例正常运行。

## 验证记录

| 日期 | 驱动 | 结论 |
|---|---|---|
| 2026-11-06 | 驱动包 0.0.1105.2227，不含 16 位输入输出与 varying 读法的处理 | 16 位输入输出第 1 组逐条单独运行：205 条 `16bit_storage.input_output_*` 在编译管线时断言崩溃，退出码 `0xC0000409`。`float16.logical*` 的 9 条向量几何用例单独运行时不崩溃。`variable_init.output.floatarray` 失败。 |
| 2026-11-06 | 含 16 位输入输出与 varying 读法处理的自编驱动，未打包，经 `VK_DRIVER_FILES` 加载 | 16 位输入输出第 1 组：逐条单独运行一次、运行器成批运行一次，215 条都 `Pass`。 |
| 2026-11-06 | 同上 | 16 位输入输出第 2 组：1,522 条里 `Pass` 1,297、`NotSupported` 225（`shaderFloat64`），没有失败与崩溃。与抽样逐条对比，没有变差的：214 条由 `Crash` 变为 `Pass`；188 条外壳、域用例由 `NotSupported` 变为 `Pass`，原因是抽样运行时装的驱动没有报细分，现装的驱动包 0.0.1105.2227 报细分，单独运行其中两条也 `Pass`。 |
| 2026-11-06 | 驱动包 0.0.1105.2227；不含推送描述符集上传修复的自编驱动 | 推送描述符第 1 组的 3 条（采样图像、存储图像、`pipeline_robustness` 各 1 条）逐条单独运行，两个驱动结果相同，都 `Fail`，原文 `vk.endCommandBuffer(commandBuffer): VK_ERROR_UNKNOWN`，stderr 有 `rejected descriptor resource table entry (set=0, status=2, address=0x0, …)`。 |
| 2026-11-06 | 含推送描述符集上传修复的自编驱动，未打包，经 `VK_DRIVER_FILES` 加载 | 推送描述符第 1 组：运行器成批运行两次（修复的工作区与最终提交各一次），204 条都 `Pass`，日志里没有被拒的资源表项。 |
| 2026-11-06 | 同上 | 推送描述符第 2 组：3,000 条里 `Pass` 1,408、`NotSupported` 1,592，没有失败与崩溃。与抽样逐条对比只有 204 条由 `Fail` 变为 `Pass`，`NotSupported` 的用例两次相同。 |
| 2026-11-06 | 含 16 位输入输出、推送描述符集上传与内部几何着色器 16 位槽三处的自编驱动，未打包，经 `VK_DRIVER_FILES` 加载 | 16 位输入输出第 1 组 215 条、推送描述符第 1 组 204 条都 `Pass`；16 位输入输出第 2 组 1,522 条 `Pass` 1,297、`NotSupported` 225，与上一轮相同。`vkgfx` 的 `io16poly` 64 个判定像素全错，`io16store` 3,783 个错 1,830 个，都失败，其余 6 项 `PASS`。 |
| 2026-11-06 | 包 30.0.1106.1134 | `vkgfx` `RESULT pass=6 fail=2`：`io16poly` 第一个错像素 `(63,0)`、`io16store` 第一个错像素 `(1,1)`，读回都是 `255,0,0,0`，期望 `255,0,128,255`，符合 rast 段没有收窄回 16 位的错法。215 条、204 条全部 `Pass`，1,522 条 `Pass` 1,297、`NotSupported` 225，都没有退步 |
| 2026-11-12 | 包 30.0.1112.1216 | `binding_model.unused_invalid_descriptor.write.invalid.combined_image_sampler` 单独一个进程 `Pass`（此前 `Assertion failed: !"Unsupported sample count"`）。夜间崩溃过的两批 20,000 条 4 个进程并行（每个进程一个着色器缓存文件）：到时限 4 批中 3 批运行完，第 3 批停在第 3,236 条；有结果的 18,235 条 `Pass` 10,492、`NotSupported` 7,743，没有崩溃；运行完的 3 批 `.err` 里没有 `SPIR-V parsing FAILED`；上面两条 SPIR-V 解析失败的用例都 `Pass` |
| 2026-11-29 | 电脑，NVIDIA GeForce RTX 4070 SUPER，x64 的 `vkgfx`（不经 PanVK） | `noattach-layers-256` `PASS`（`layers_hit=256/256`），末行 `RESULT pass=7 fail=0 exit=0`；主机单测 `panvk_tiler_oom` 末行 `RESULT pass (0 failure(s))` |
| 2026-11-29 | 开发板，含增量渲染四处修改的驱动，两个架构 | `vkgfx` 的 `noattach-layers-256` `FAIL`（`VK_ERROR_DEVICE_LOST`，`RESULT pass=8 fail=1`）；`d3d12probe -rplayers` 的 `rpl_layered_256` `removed=0x887a0006`。内核日志没有 `unhandled page fault` 与 `CS_FATAL`；堆 64 块用满之后被拒 7～15 次（相隔约 270 ms），`CollectDbgInfo reason 0x141`、`ResetEngine` |
| 2026-11-30 | 电脑，x64 | 主机单测 `panvk_tiler_oom`（含诊断记录的用例）13 行 `TEST … ok`，末行 `RESULT pass (0 failure(s))` |
| 2026-11-30 | 电脑，x64，增量渲染各轮改为按层预建描述符之后 | 主机单测 `panvk_tiler_oom` 15 行 `TEST … ok`（含 `multiview-0x8201-first`、`multiview-0x8201-second-td1`），`TEST variant-sizes ok (largest 592, with tracing 656, with diag 976, of 2048 bytes)`，末行 `RESULT pass (0 failure(s))`。开发板上没有运行 |
| 2026-11-30 | 包 30.0.1130.324，两个架构，`PANVK_DEBUG=tiler_oom_diag` | 增量渲染的取证：`vkgfx` 的 `noattach-layers-256` 仍 `FAIL`（`RESULT pass=8 fail=1`），`d3d12probe -rplayers` 的 `rpl_layered_256` 仍 `removed=0x887a0006`。49 轮记录都是 `at entry 0 with a polygon list (first -1, last -1), 1 with completed chunks, 0 with a polygon list but no completed chunks`；第 1 个描述符 `polygon_list 0x0`，完成链两端 `0x8600200`、`0xa00200` 逐轮互换；被拒的间隔恒为 284 ms。结论：分块停在第 1 个描述符，另两种原因排除（[排障](troubleshooting.md)第 1 节） |
| 2026-11-30 | 包 30.0.1130.324，ARM64，`PANVK_DEBUG=tiler_oom_diag`，预算不计入描述符层数的驱动 | 按层数与边长的 17 组：`1x16384`～`5x16384`、`8x2048`、`8x1024` `PASS`，堆停在 2 块；`256x1024` `PASS`，堆 3 块；`256x2048` `PASS`，堆 16 块；`6x16384`、`7x16384`、`8x16384`、`16x16384`、`8x8192`、`8x4096`、`256x4096`、`256x8192` `FAIL`，堆 64 块、`not grown`、`td0=0x0`。`d3d12probe -rplayers` 记 `TEST rpl_layered_256 FAIL a<n> device removed: …`。结论见[排障](troubleshooting.md)第 1 节的"原因" |
| 2026-11-30 | 电脑，x64，分块指针表的预算计入描述符层数之后 | 主机单测 `panvk_tiler_oom` 16 行 `TEST … ok`（含 `TEST bin-ptr-budget ok`），末行 `RESULT pass (0 failure(s))`；`panvk` 套件 53 项全部 `OK`。开发板上没有运行 |
| 2026-11-30 | 电脑，NVIDIA GeForce RTX 4070 SUPER，x64 的 `vkgfx`（不经 PanVK） | 新增 `--na`：`--na 2x64 --na 8x2048 --na 256x16384` 三行 `TEST noattach-<层数>x<边长> PASS`（`layers_hit` 各为 `2/2`、`8/8`、`256/256`），末行 `RESULT pass=9 fail=0 exit=0`；`--na 0x64`、`--na 8x8` 退出码 64；不带 `--na` 时仍是 `TEST noattach-layers-256 PASS`，末行 `RESULT pass=7 fail=0 exit=0` |
| 2026-12-03 | 包 30.0.1203.0413，三个架构，切片 `VK-CMD-GFX:all` | 分块指针表的预算计入描述符层数与稀疏多视图层数的修复上板：三个架构 `vkgfx` 都有 `TEST noattach-layers-256 PASS`，切片末行 `BOARD-RUN: PASS (pass=39 fail=0)`，没有设备移除。 |
| 2026-12-08 | 包 30.0.1208.30，三个架构，切片 `VK-CMD-GFX:all` | 通过：三个架构 `vkgfx` 都是 `RESULT pass=9 fail=0 exit=0`，`io16poly`、`io16store` 两条 16 位 varying 用例与 `noattach-layers-256` 都 `PASS`；`d3d12probe -rplayers` 的 `rpl_flat`、`rpl_layered_256` 都 `PASS` |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-CMD-GFX:all`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`、`mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c`、`mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c`、`mesa:src/panfrost/vulkan/panvk_passthrough_gs.c`、`mesa:src/panfrost/vulkan/panvk_vX_device.c`、`mesa:src/panfrost/vulkan/panvk_vX_shader.c`、`mesa:src/panfrost/vulkan/panvk_nir_lower_poly.c`、`mesa:src/panfrost/vulkan/panvk_io16.h`、`mesa:src/panfrost/vulkan/panvk_nir_lower_gs.c`、`mesa:src/panfrost/vulkan/panvk_viewport_array.h`、`mesa:src/panfrost/vulkan/panvk_draw_set_mask.h`、`mesa:src/panfrost/vulkan/panvk_vX_cmd_desc_state.c`、`mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c`、`mesa:src/panfrost/vulkan/csf/panvk_vX_exception_handler.c`、`mesa:src/panfrost/vulkan/panvk_descriptor_calc.h`、`mesa:src/panfrost/vulkan/panvk_sample_count.h`、`mesa:src/panfrost/vulkan/panvk_spirv_options.h`、`mesa:src/panfrost/vulkan/panvk_vX_nir_lower_input_attachment_loads.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `all` | 切片 | `VK-CMD-GFX:all` | — |

- `code` 取 [README.md](README.md)"代码位置"表里的源文件（不含单测），另加 [design.md](design.md) 写到的五个落点：tiler OOM 异常处理程序 `csf/panvk_vX_exception_handler.c`、资源表项的检查 `panvk_descriptor_calc.h`、图像实际使用的采样数 `panvk_sample_count.h`、SPIR-V 的解析选项 `panvk_spirv_options.h` 与输入附件读的降低 `panvk_vX_nir_lower_input_attachment_loads.c`。README 表里的 `src/panfrost/lib/`（上游的公共工具）与 `src/panfrost/lib/kmod/pan_wddm_kmod_submit.c`（[任务提交](../../../umd-common/kmod-win/submission/README.md)的代码）不写进来；输入附件读目标的判定在公共头 `panvk_shader.h`，时间戳链头在 `csf/panvk_cmd_buffer.h`，也不写进来。`panvk_vX_cmd_draw.c`、`panvk_vX_shader.c`、`panvk_vX_device.c`、`csf/panvk_vX_gpu_queue.c` 等文件里也有别的模块的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，上面"单元测试"一表的 `panvk_sample_locations`、`panvk_godot_spv`、`panvk_nir_lower_poly`、`panvk_passthrough_gs`、`panvk_polygon_mode_gs`、`panvk_viewport_array`、`panvk_draw_set_mask`、`panvk_ia_target`、`panvk_tiler_oom` 都在其中；套件里别的单测失败时这一项同样不通过。
- 切片 `all` 是本模块的验收：每个探针架构的 `d3d12probe -rplayers` 与 `vkgfx` 各运行一次，离屏，无人值守。"判据"一节其余各行的一致性测试（`deqp-vk`）不在判据文件里，不进本表。
