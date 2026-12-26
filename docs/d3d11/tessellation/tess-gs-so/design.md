# 细分接几何着色器的设计

有几何着色器时，细分链的输出接进几何着色器链。本文件写一笔这类绘制怎么派发（第一节）、几何链看到的输入（第二节）、写内存的域（第三节）、流输出（第四节）、间接补丁绘制（第五节）、统计口径（第六节）与未接的项（最后一节）。

## 一笔绘制在 GPU 上接两条链

细分链的输出数量（索引数，＝域软件变体的线程数）由外壳写下的细分因子决定，只有 GPU 知道。本驱动不把它读回 CPU：细分链与几何链在同一批次里依次派发，几何链的 setup 内核在 GPU 上按细分链写下的输出绘制参数算自己的网格与缓冲。做法照 asahi 的 `agx_draw_patches`（细分之后按 `out_draws` 发间接绘制重新进入 `draw_vbo`，几何着色器经 `libagx_gs_setup_indirect` 按间接输入处理）与 PanVK 的 `cmd_gs_prepare_gpu_params` / `cmd_gs_launch_chain`（细分接几何着色器时 setup 内核读细分前缀和写的输出绘制参数）。

| 段 | 做什么 | 数量从哪里来 |
|---|---|---|
| 1～2 | 软件顶点（控制点写进顶点输出缓冲）、外壳（每补丁一个工作组） | CPU 的计划（`panfrost_tess_plan_draw`） |
| 3～5 | 细分器计数、前缀和、细分器写域点；前缀和把输出绘制参数（u32 索引数、实例数 1、首个索引）写在批内存池里 | 同上 |
| 几何链 0 | setup 内核（`panlib_gs_setup_indirect`）读输出绘制参数，改写两份参数缓冲，从本批的细分 heap 分顶点输出缓冲、count 缓冲与输出索引缓冲，写软件顶点段与几何段的工作组数 | GPU |
| 几何链 1～5 | 域软件变体（一个索引一次调用）、count 着色器、前缀和、pre-GS、主 GS，按 setup 内核写的工作组数派发（`csf_launch_gs_compute` 的 `grid_addr`） | GPU |
| 几何链 6 | rast 段，数量从 `poly_geometry_params.draw` 读 | GPU |

- 派发入口是 `pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw`：细分链五段派发完，换回原顶点着色器的程序槽，发域阶段的资源（`panfrost_tess_emit_domain_resources`），把输出绘制参数的地址交给几何链的计划（`panfrost_gs_plan::unroll_in_draw`），再调 `panfrost_gs_dispatch_chain`。
- 几何链的计划由 `pan_gs.c` 的 `panfrost_gs_plan_init` 按输入 `from_tess` 填（`panfrost_gs_input`）：CPU 只定各级程序、rast 的绘制形态与 setup 内核要的常数；`dynamic` 为真，网格与缓冲不在 CPU 上算。
- 外壳与软件顶点每笔只执行一遍，外壳里写外部内存的指令照常保留；不交批、不等 GPU，渲染通道不断开。
- setup 内核分配失败（细分 heap 装不下）时把这一笔清成 0 个图元并在 `heap->bottom` 置溢出位（`geometry.cl` 的 `pan_gs_drop_draw`）；`RK_TESS_DEBUG=1` 时 flush 之后读这一位写原因（`panfrost_tess_heap_diag_check`），另为每批写一行用量。
- 细分 heap 的用量：接几何着色器时几何链的缓冲也从这块 heap 分，补丁数与索引数在 GPU 上，CPU 算不出上界，这一笔因此按"上界未知"处理——`panfrost_tess_single_draw` 在派发之前先交出本批、独占新批次（`pan_tess_plan.h` 的 `pan_tess_heap_decide`，上界取整块），批内不再有别的细分绘制与它争空间。代价与理由见[细分链](../dispatch-chain/design.md)的"上界与换批"一节。
- 线程栈：细分内核、细分链两段程序与几何链各级程序的 `tls_size` 在第一个作业派发之前由 `csf_tess_take_stack` 一次取块。

## 几何着色器看到的输入

| 项 | 取值 |
|---|---|
| 输入图元 | 细分输出的图元：点模式输出点、等值线域输出线、其余输出三角形（`pan_tess_chain.h` 的 `pan_tess_rast_prim`） |
| 输入图元与几何着色器的声明 | 两者必须相同（`pan_tess_gs_input_matches`）。域着色器字节码建的流输出对象不适用：它的内部直通几何着色器按细分输出的图元编，永远相符。不同时整笔不画并写原因（`tessellation output does not match the geometry shader input primitive`，限频头 4 次之后每 1024 次）。两个取值在 CPU 上都已定，`panfrost_tess_draw_vbo` 在派发细分链之前判一次，几何链的计划入口再判一次 |
| 顶点 | 域的软件变体（`panfrost_tes_compile_sw`）按调用号经 `poly_load_tes_index` 取细分器写的 u32 索引与域点，输出写进顶点输出缓冲；输出掩码取它自己的那一份 |
| 实例数 | 1：细分器把全部实例的补丁展开进同一份索引缓冲，输出绘制参数的实例数是 1 |

## 写内存的域

应用没有绑几何着色器而域写外部内存时（`pan_sidefx.h` 的 `pan_sidefx_route_tes_bound`），派发之前绑一份内部直通几何着色器（`pan_gs.c` 的 `panfrost_gs_tess_domain_passthrough`，按细分输出的图元各编一份，缓存在域 CSO 上），之后与"补丁拓扑 + 应用几何着色器"的绘制完全相同：域的软件变体作几何链第一段，每个域点执行一次。这一笔结束时几何槽恢复成绑之前的状态（`panfrost_tess_restore_geometry_slot`）。

## 流输出

- 写入口是几何链：应用的几何着色器，或前端用域着色器字节码建的只做流输出对象（几何槽里是带声明的域 CSO，补丁绘制时取它按细分输出图元建的内部直通几何着色器，`panfrost_gs_tess_passthrough`）。截断与偏移推进都在 GPU 上：pre-GS 按 `xfb_size` 与偏移槽里的当前偏移算还能写几个整图元，rast 段按 `xfb_verts` 截断。偏移只有偏移槽这一份（`panfrost_streamout_target::offset_buf`）。
- 绑着流输出目标而几何槽里没有含声明的对象时这条链没有写入口：按 D3D11 功能规范 14.6 节忽略那些目标，仍然画。
- 声明用到而没绑目标的槽按已满的缓冲处理（同一节）：这条流什么也不写，`PrimitiveStorageNeeded` 仍然计数。
- 剪空（`rasterizer_discard` 或这一批的视口与剪刀剪空整个目标）时的处置用 `pan_tess_cull.h` 的 `pan_tess_cull_decide`：这一笔要写流输出（声明用到且绑着目标的槽不为空，`pan_tess_cull_written_so_slots`），或光栅化之前的某一级（顶点、外壳、域、几何着色器）写外部内存、管线统计查询正在计数（`pan_cmdstream_gs.c` 的 `panfrost_prerast_side_effects`）时，各段仍然派发，只有像素没有去处；三样都没有时整笔不派发。两个槽位图取 `pan_gs.c` 的 `panfrost_gs_so_declared_slots` 与 `panfrost_gs_so_bound_slots`，与几何链计划里的 `so_used`、`so_bound` 同一口径。`RasterizedStream` 不在程序写到的流中时同样算丢弃光栅化。
- 流输出统计、溢出谓词与 `DrawAuto` 都读 GPU 上的同一套计数与偏移，CPU 不读回：查询的 Begin / End 由命令流把 `ctx->so_counters` 拷进查询的结果缓冲（`pan_context.c` 的 `panfrost_query_gpu_snapshot`）；`DrawAuto` 的顶点数由命令流按偏移槽算好写成一条间接绘制命令（`pan_csf.c` 的 `csf_emit_drawauto_args`），补丁绘制按它走间接补丁绘制（下一节）。

## 间接补丁绘制

参数缓冲里的命令（含 `DrawAuto` 由命令流算好的命令）在 GPU 上接链，照 PanVK 的 `cmd_tess_launch_chain_indirect`：

1. setup 内核（`panlib_tess_setup_indirect`）按命令的顶点数与实例数算补丁数，从细分 heap 分外壳输出缓冲、坐标分配表、计数与软件顶点输出缓冲，写软件顶点、外壳、细分器三段的工作组数（`pan_tess_chain::wg_counts`）；
2. 软件顶点段按 1×1×1 的组派发：命令流把命令的顶点数与实例数写进它的工作组数与 `poly_vertex_params::grid`（setup 内核按 64 宽算的那一份不适用）；起始顶点（带索引时是基准顶点）补进软件顶点变体的 `load_first_vertex` 系统值，起始实例加到每实例属性的偏移上（`csf_patch_sw_vs_draw_params`）；
3. 外壳、细分器计数、前缀和、细分器写域点照直接绘制派发，网格取 setup 内核写的工作组数（细分器内核经 `panlib_dynamic_csf`，`pan_precomp.c` 在动态网格时不写 `JOB_SIZE_*`，按装好的值补推常量里的工作组数）；
4. 之后的 rast 段或几何链与直接绘制相同，都按输出绘制参数在 GPU 上接着画。

一次间接调用的多笔绘制在 CPU 上逐笔接链（笔数在 CPU 上）。笔数在 GPU 缓冲里的间接绘制在 `panfrost_draw_vbo` 开头一处回退成直接绘制（`panfrost_draw_indirect_fallback`）。

### 域着色器字节码建的只做流输出的对象

D3D 允许用顶点或域着色器的字节码建只做流输出的对象，语义是几何阶段直通：写进流输出的是几何阶段之前最后一级的输出。域的输出不是顶点着色器的输出，以域为来源时驱动收到的是域的 TGSI 加流输出声明组成的几何着色器状态，panfrost 一侧编译一份**内部直通几何着色器**。

来源阶段只在绘制时一处决定，与建对象时收到的字节码无关（vkd3d-proton 同样只在一处按"几何阶段之前最后一级"选流输出阶段 `[参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5766-5771]`）：

- 建对象：空字节码、`vs_5_0` 与 `ds_5_0` 字节码都按不带几何着色器的流输出（`so_only`）只保留声明，不翻译（`TessShaderPolicy.h` 的 `CheckSoProgramType`）。D3D11 运行时的实际传法是空字节码。
- 绘制前：`Shader.cpp` 的 `ShaderResolveStreamOutVs` 按 `TessShaderPolicy.h` 的 `SoPassthroughFeed` 判来源：绑着域着色器时以域为来源，否则以顶点着色器为来源。`CreateStreamOutVariant` 取来源着色器自己的 TGSI（域是按签名翻译的那一份），把声明里的 D3D 输出寄存器号按来源的输出映射换成 TGSI 输出号：域来源调 `create_gs_state` 建出状态绑进几何槽，顶点槽绑普通的顶点着色器；顶点来源调 `create_vs_state` 建出"顶点 + 流输出"绑进顶点槽。

细节：

- 缓存：建出的状态记在来源着色器对象上（`Shader::so_ds_handle` 或 `so_vs_handle`，`ShaderSoVariant`），按 `so_only` 对象的序号识别，换了 `so_only` 对象才重建；来源着色器销毁时一起删除，还绑着就先解绑。`GsSetShader` 改绑几何槽时先解绑域来源的状态，仍以域为来源时下一次绘制重新绑上。
- `RasterizedStream`：11.x 建入口传入的值记在 `so_only` 对象上，建出变体之后记到变体的 CSO 上（`panfrost_gs_set_rasterized_stream`），顶点与域两种来源同一处理。来源阶段只有流 0，取值非 0（1～3 与 `D3D11_SO_NO_RASTERIZED_STREAM`）时没有顶点送去光栅化，由驱动执行。
- 无法创建：声明读的寄存器来源着色器不写，或驱动拒绝（下表"建对象的拒绝"）时不绑变体，日志写一行原因（`DS+SO variant … NOT created` 或 `VS+SO variant … NOT created`）；域来源的补丁绘制按"绑着目标而没有写入口"整笔不画，顶点来源改绑普通顶点着色器、不写流输出。
- 依据：开发板实测，`vs_5_0` 建的只做流输出的对象日志是 `shader code: none`；`ds_5_0` 建的对象创建成功，panfrost 却从未收到域建的几何状态，补丁绘制全部以"绑着目标而没有写入口"被拒绝。即运行时对两种对象都传空字节码，只能在绘制时按绑定区分来源。

panfrost 一侧在补丁绘制时按细分输出的图元生成内部直通几何着色器（`pan_gs.c` 的 `panfrost_gs_tess_passthrough`，共用生成器 `src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_passthrough_gs`），之后与应用的几何着色器同一条几何链，见"流输出"一节。

探针里 `tess_domain_so`、`tess_cull`、`tess_cp`、`tess_so`、`tess_idx`、`tess_inst`、`tess_indirect` 与 `tess_primid` 的流输出那一段都用这种对象（`fl11probe.c` 的 `mk_ds_so`）。以域为来源的整链（包括上面这张表）在本机执行不到：本机没有能执行细分的设备，`-swdll` 整组记 SKIP。这条路径已在开发板上随 `-tess` 的 `tess_domain_so` 验证通过（38 组，与 WARP 逐位相同）；内部直通几何着色器不生成图元号仍是未接项。

## 统计口径

- 补丁绘制（直接、间接与 `DrawAuto`）：`IAVertices`、`VSInvocations`、`HSInvocations` 与补丁拓扑的 `IAPrimitives` 由输入装配统计内核在进细分链之前在 GPU 上加（`pan_cmdstream_gs.c` 的 `panfrost_ia_stats`），不回退成直接绘制。
- `DSInvocations` 由细分器内核累加；后面接几何着色器时两个 C 计数由几何链的 pre-GS 在 GPU 上数，细分链的 `increment_stats` 为 0——两处都加就把同一个图元数算两遍。统计缓冲与几何链共用一份（`pan_gs_ensure_stats`），Begin / End 由命令流拷快照。

## 未接的项

| 项 | 现在 |
|---|---|
| 内部直通几何着色器不生成图元号 | 直通程序只搬来源写过的输出：域不写 `SV_PrimitiveID`、像素着色器却读它时，片元读到未定义值。D3D 的语义是此时像素着色器读到绘制的图元号。要按像素着色器读不读 `SV_PrimitiveID` 给直通程序加一个由图元号生成的输出，缓存的键多一项 |
| 0 个输出控制点的间接补丁绘制 | setup 内核要求外壳的输出控制点数大于 0，否则把这一笔清成 0 个补丁（`tessellation.cl` 的 `pan_tess_drop_draw`）；直接绘制放行 0 个输出控制点 |
