# 细分接几何着色器的参考

本文件写有几何着色器时的开关、几何链输入的取值、内部直通几何着色器的取值、日志行与代码位置。为什么细分接几何着色器在 GPU 上接链见[设计](design.md)。

## 开关

| 开关 | 作用 |
|---|---|
| `RK_GS` | 外壳与域两个阶段、几何着色器共用一个开关：Mali v10 及以上且不等于字符串 `0` 时打开。关掉时补丁拓扑的绘制整笔不画并写原因（[panfrost 的外壳与域阶段](../pan-stages/reference.md)的"开关"） |
| `RK_GS_DEBUG` 的位 | 排障用，缺省都不设：位 1 不派发 pre-GS、位 2 rast 用 CPU 算的数直接画（不读间接参数）、位 4 每次带几何着色器的绘制都记摘要行、位 8 剪空的批里写流输出的 IDVS 不把正反两面都剔除（面剔除按光栅化状态，像素着色器仍关，剪刀框仍取收成的一格；原因见[设计](design.md)的"帧缓冲没有附件、或这一笔被整笔剪掉时 rast 段的光栅化"一节） |
| `RK_TESS_FACTORS=1` | 只用于取数，缺省关。每笔直接补丁绘制登记一条（另持外壳输出缓冲所在池 BO 的引用：按缓冲的 CPU 地址在本批池登记的 BO 里找，找不到时不登记，写 `panfrost: tess factors NOT read back for batch #%llu (failure %u): the hull output buffer (cpu %p) is in none of the batch pool's BOs`），批次交出并完成之后读每个补丁在 tess 参数缓冲里的前 6 个 float（外壳写的 `outer[0..3]`、`inner[0..1]`）并逐补丁打一行 `panfrost: tess factors: patch %u of %u: outer … inner … (tcs buffer 0x…, stride %u)`。用来判"每补丁的因子是不是读到了对的那一份"（`tess_cull` 的因子裁掉、`tess_primid`/`tess_inst` 的条数）。等这块池 BO 失败（设备已移除）时不读，写 `panfrost: tess factors NOT read back: wait for the hull output buffer failed (tcs buffer 0x%llx, %u patches)`。间接补丁绘制的补丁数在 GPU 上，不登记 |

## 几何链的输入

细分输出接几何链时，`panfrost_tess_single_draw` 给 `panfrost_gs_plan_init` 的输入（`pan_context.h` 的 `struct panfrost_gs_input`）：

| 字段 | 取值 |
|---|---|
| `draw` | 空：数量在 GPU 内存里 |
| `indirect_draw` | 细分前缀和写的输出绘制参数（`pan_tess_chain::out_draws`，五个字照 `VkDrawIndexedIndirectCommand` 排：u32 索引数、实例数 1、首个索引、0、0）。CPU 不读回 |
| `from_tess` | 真 |
| `tess_prim` | 细分输出的图元：点、线、三角形三者之一（`pan_tess_rast_prim`） |
| `tess_outputs` | 域软件变体写进顶点输出缓冲的输出掩码 |

几何着色器声明的输入图元与细分输出的图元在派发细分链之前比一次（`pan_tess_chain.h` 的 `pan_tess_gs_input_matches`，相等判定，邻接族声明一律算不符），不符时整笔不画并写原因。

## 计划里的取值

`panfrost_gs_plan_init` 的 `from_tess` 分支：

| 计划字段 | 取值 | 与几何着色器路径的差别 |
|---|---|---|
| `from_tess` | 真 | 几何着色器路径不设这一位 |
| `dynamic` | 真 | 间接绘制同样为真；直接绘制为假 |
| `instances` | 1 | 应用绘制取 `info->instance_count`。细分器把全部实例的补丁展开进同一份索引缓冲 |
| `index_size` | 0 | 应用绘制取 `info->index_size`；细分这一路的索引是细分器写在 heap 里的 u32 索引，域软件变体按调用号经 `poly_load_tes_index` 自己取 |
| `in_mode` | 细分输出的图元 | 应用绘制按拓扑分解 |
| `unroll_in_draw` | `out_draws` | setup 内核按它在 GPU 上写各级网格、`input_primitives` 与 rast 的绘制参数，缓冲从本批的细分 heap 里分 |
| `outputs` | `tess_outputs` | 应用绘制取前置顶点着色器软件变体的那一份（两个掩码各自排自己的行，不能混用） |
| `so_used` | 声明用到的缓冲槽位图 | 相同 |
| `start_instance` | 取 `info->start_instance`。它只进软件顶点段的逐实例取数偏移，域侧的 `SV_InstanceID` 仍从 0 起 | 相同 |

## 内部直通几何着色器

| 项 | 取值 |
|---|---|
| 输入图元 | `pan_nir_passthrough_gs` 的输入图元取细分输出的图元（点、线、三角形），输入顶点数就是每图元顶点数 |
| 输出图元与计数 | 输出拓扑取同族的带形（点→点、线→线段带、三角→三角带，`pan_nir_passthrough_gs`），poly 的静态拓扑优化再按编译期的发射索引把它折回列表（`match_list_topology` 里的 `u_decomposed_prim`）：形状 `static-per-instance`，每图元索引数等于该图元的顶点数（点 1、线 2、三角 3），count 字 0、不带前缀和（每个输入图元固定发一个图元，计数在编译期已知）。日志的 `out` 一项因此与 `in` 同族，见下面的样例 |
| 搬的输出 | 来源（流输出对象的域 NIR）的 `outputs_written` 逐个原样搬，含 `SV_PrimitiveID` 与两个整层选择；来源不写位置时每个输出顶点写 NaN 位置 |
| 缓存 | 一份程序对应一种输入图元，挂在流输出对象 CSO 上按图元索引的数组里（`pan_gs_passthrough_cache`），随对象释放；建失败的图元记下，不再重编；点、线、三角形之外的图元写原因并整笔不画 |
| 选项 | 取屏幕的几何阶段编译器选项（`nir_options[MESA_SHADER_GEOMETRY]`） |
| 建立时机 | 每种图元第一次补丁绘制，在派发细分链之前（`panfrost_gs_tess_passthrough`）；这一笔里换进几何槽，结束时恢复 |
| 建对象时的拒绝 | 声明一条不剩（`the stream output declaration has no entry`）。域的全部输出都由直通程序逐顶点搬 |
| 绘制时的拒绝 | 图元不是点线三角（越界）；降低后留下不认的内部指令（`intrinsic %s left after lowering`）；某一段编出空二进制（`a program compiled to an empty binary`）；分配失败（`out of memory for the … cache`） |
| 只对补丁拓扑 | 非补丁拓扑的绘制命中 `PAN_GS_SKIP_TESS_SO_DRAW`（几何槽里不是几何着色器时，`panfrost_gs_draw_supported` 先判这一条） |

## 日志行

前导名与限频口径同几何着色器路径：同一原因头几次全写、之后按固定间隔一行。几处编号不是同一件事：行尾的 `#%u of this kind` 是限频计数，`(failure %u)` 是各自那一处的失败次数（每一处一个计数器），第 3 行的 `#%u` 是直通程序的序号（`panfrost_gs_tess_passthrough` 自己的建程序计数，从 1 起）。第 1、2 行的 `mode` 一项取 `u_prim_name(info->mode)`：补丁拓扑（`MESA_PRIM_PATCHES`，取值 14）不在 `u_prim.c` 的 `DEBUG_NAMED_VALUE` 名单里，`debug_dump_enum` 查不到名称时回 `0x%08x`，第 1 行的 `mode` 实打是 `0x0000000e`；点、线、三角形在名单里，写名称（第 2 行）。

```
panfrost: draw with a geometry shader skipped (tessellation output does not match the geometry shader input primitive: geometry shader input MESA_PRIM_LINES, tessellation output MESA_PRIM_TRIANGLES; mode 0x0000000e, 8 vertices x 1 instances; #1 of this kind)
panfrost: draw with a geometry shader skipped (the stream output object was built from domain shader bytecode; it only works with patch topology (its input is the tessellation output); mode MESA_PRIM_TRIANGLES, 3 vertices x 1 instances; #1 of this kind)
panfrost: internal passthrough geometry shader #1 compiled: MESA_PRIM_TRIANGLES in, MESA_PRIM_TRIANGLES out, 3 indices/prim, poly shape static-per-instance, 0 count words, stream output
panfrost: the internal passthrough geometry shader for the stream output object built from domain shader bytecode NOT created (failure 1): a program compiled to an empty binary (input MESA_PRIM_TRIANGLES); patch draws with it are skipped
panfrost: draw with patch topology and a stream output object built from domain shader bytecode skipped: the tessellation output primitive MESA_PRIM_TRIANGLE_STRIP is not points, lines or triangles, the internal passthrough geometry shader cannot take it (#1 of this kind)
```

| 行 | 级别与限频 | 说明 |
|---|---|---|
| 1 | WARNING，头 4 次与之后每 1024 次 | 声明与细分输出图元不符：两个图元的名称 |
| 2 | 同上 | 域字节码建的流输出对象遇到非补丁拓扑 |
| 3 | INFO，头 16 次与之后每 64 次 | 直通几何着色器编成：序号、输入输出图元、每图元索引数、poly 的形状、count 字数、是否带前缀和与流输出。直通程序的这几项是固定的：形状 `static-per-instance`、索引数等于每图元顶点数、0 个 count 字、不带前缀和 |
| 4 | ERROR，头 16 次与之后每 64 次 | 直通几何着色器没编成：失败计数、原因、输入图元 |
| 5 | ERROR，头 4 次与之后每 1024 次 | 细分输出的图元不是点线三角 |

绑着流输出目标而几何槽里没有带声明的对象时这一笔没有写入口，按功能规范 14.6 节忽略那些目标照常画，不写日志。

剪空的批里派发 IDVS 时，`pan_csf.c` 的 `csf_emit_draw_state` 写一行（INFO，前 16 次与之后每 64 次）。行内取值：IDVS 序号；`rasterizer_discard` 与"剪刀把整批剪空"两个条件各取 0 或 1；打包后的 64 位剪刀框；面剔除。面剔除正常时写 `front and back faces culled`，设了 `RK_GS_DEBUG` 位 8 时写 `faces as in the rasterizer state (RK_GS_DEBUG 8)`。开发板上据此确认写流输出的绘制采用了这一支：

```
panfrost: IDVS draw #1 in a culled batch (rasterizer_discard 0, scissor culls everything 1): scissor box 0x0000000100000001, fragment shader off, front and back faces culled
```

剪刀框的取值随范围变化，上面的取值是格式样例，未在开发板上读出。

前端（D3D 用户态驱动的日志）在空字节码建的只做流输出对象以域为来源时写一行（前 8 次与之后每 64 次）。下面两行是格式样例，取值按探针 `tess_domain_so` 的声明构造，未在开发板上读出：

```
stream output #1: DS+SO variant for SO decl 3: created (4 outputs, buffer strides 4/0/0/0 dwords, rasterized stream 0xffffffff)
stream output #2: DS+SO variant for SO decl 4: NOT created (4 outputs, buffer strides 4/0/0/0 dwords, rasterized stream 0x0), reason: declaration entry 1 reads D3D output register 1, which the domain shader does not write
```

`SO decl` 是 `so_only` 对象的序号。建 `so_only` 对象时的那一行（`GS-less SO decl … -> attached at draw time to the bound domain shader, else to the bound VS`）写明来源在绘制时按绑定定。

建成时另按声明逐条写一行：每条声明落到哪个 TGSI 输出的哪几个分量、装进记录的哪个字。记录里某一个字"一处是 0 而另一处不是"时先用它排除捕获错分量（前端把 D3D 的输出寄存器号换成 TGSI 输出的那一步）：

```
stream output #1: SO decl 3 entry 0: D3D output register 1 -> TGSI output 1, component 0..0, buffer 0 at dword 0, stream 0
stream output #1: SO decl 3 entry 2: D3D output register 1 -> TGSI output 1, component 2..2, buffer 0 at dword 2, stream 0
```

`D3D output register` 是声明里的寄存器号，`TGSI output` 是换算后域程序的输出号，`component a..b` 是取哪几个分量，`at dword` 是这条在记录里的字偏移（一条记录的总字数是四个缓冲的步长之和）。

每笔的派发摘要由 `panfrost_gs_log_draw` 写（`panfrost: GS draw #…`：几何着色器序号、几何链的形状、绘制拓扑、顶点数、起始与图元数、实例数与起始实例，之后是各级的派发与各缓冲地址）：前 16 次与之后每 256 次一行；带流输出的绘制单独计数，前 16 次与之后每 64 次一行。`tess_gs` 的四种几何着色器都在这条链上。

## 代码位置

| 内容 | 位置 |
|---|---|
| 声明相符判定 | `src/gallium/drivers/panfrost/pan_tess_chain.h` 的 `pan_tess_gs_input_matches` |
| 声明与细分输出不符的拒绝（写原因、限频） | `pan_gs.c` 的 `panfrost_gs_tess_input_agrees`；两处调用：`pan_cmdstream_tess.c` 的 `panfrost_tess_draw_pass`（派发细分链之前）与 `pan_gs.c` 的 `panfrost_gs_plan_init`（最后的处理） |
| 几何链的输入（`from_tess`、实例数 1、不填索引缓冲、数量取 `out_draws`） | `pan_gs.c` 的 `panfrost_gs_plan_init`，输入结构 `struct panfrost_gs_input` 在 `pan_context.h` |
| 接线（细分五段之后在本批里接几何链） | `pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw` 的 `with_gs` 一支 |
| 绕向：取外壳声明的输出拓扑（接不接几何着色器同值） | `pan_tess_params.h` 的 `pan_tess_fill_static_params`；取值在 `pan_tess.c` 的 `panfrost_tess_chain_vs_hull` |
| 直通几何着色器的 NIR 与按图元的缓存 | `pan_gs.h` 的 `panfrost_gs_passthrough_nir`（共用生成器 `src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_passthrough_gs`）；`pan_gs.c` 的 `pan_gs_passthrough_get`、`pan_gs_passthrough_cache` |
| 直通几何着色器的生成、三槽缓存与拒绝 | `pan_gs.c` 的 `panfrost_gs_tess_passthrough`；建对象时认出域阶段与声明转写在同文件的 `panfrost_create_gs_state` |
| 声明用到而没绑目标的槽按已满的缓冲 | `pan_gs.c` 的 `panfrost_gs_plan_upload`（`so_used` 与 `so_bound`） |
| 空字节码建的只做流输出对象的来源与"域 + 流输出"几何状态 | d3d10umd 的 `TessShaderPolicy.h` 的 `SoPassthroughFeed`；`Shader.cpp` 的 `ShaderResolveStreamOutVs`（绘制前，`Draw.cpp` 的 `ResolveState` 调）、`CreateStreamOutVariant`、`GsSetShader` 与 `DestroyShader` 的解绑；字段 `State.h` 的 `Shader::so_ds_handle`、`so_ds_serial`、`so_rasterized_stream` 与 `Device::so_gs_bound` |
| 画面全被剪掉时的跳过判据（三遍与几何着色器那一路共用） | `pan_tess_cull.h` 的 `pan_tess_cull_written_so_slots`（两个槽位图 → 这一笔真写得出去的槽位图）与 `pan_tess_cull_decide`（剪没剪空 + 写不写流输出 + 光栅化之前各级有没有写外部内存或管线统计计数 → 三种处置；后一项由 `pan_cmdstream_gs.c` 的 `panfrost_prerast_side_effects` 给）；两处调用都在结论 `PAN_TESS_CULL_DRAW` 时不派发这一笔（线框的捕获遍除外）：`pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw` 与 `pan_cmdstream_gs.c` 的 `panfrost_gs_single_draw`（不带细分的几何着色器绘制） |
| 剪空判据的两个流输出槽位图 | `pan_gs.c` 的 `panfrost_gs_so_declared_slots`（未编译 CSO 的声明用到的槽位图，与 `panfrost_gs_plan_init` 填 `so_used` 的那一句同一条）与 `panfrost_gs_so_bound_slots`（`ctx->streamout.targets` 里非空的那些，与计划里 `so_bound` 同一条） |
| 跳过原因串（`PAN_GS_SKIP_TESS_TOPOLOGY`、`PAN_GS_SKIP_TESS_SO_DRAW` 等） | `pan_gs.c` 的 `pan_gs_skip_names` 与 `pan_gs_skip` |
| 流输出统计的换算、按流的溢出谓词、`DrawAuto` 顶点数 | `pan_so_stats.h` 的 `pan_so_stats_convert`、`pan_so_stats_any_overflow`、`pan_so_drawauto_vertices`；读点在 `pan_context.c` 的 `panfrost_get_query_result`；`DrawAuto` 的顶点数由命令流算（`pan_csf.c` 的 `csf_emit_drawauto_args`），`RK_GS=0` 时由 `pan_cmdstream_gs.c` 的 `panfrost_drawauto_cpu_count` 算 |
| 派发摘要行 | `pan_gs.c` 的 `panfrost_gs_log_draw` |
| 单元测试 | `pan_tess_chain_test.c`、`pan_gs_tess_so_test.c`、`pan_so_stats_test.c`、`pan_tess_params_test.c`、`pan_tess_cull_test.c`；d3d10umd 的 `TessShaderPolicy_test.cpp`（第 9 组） |
