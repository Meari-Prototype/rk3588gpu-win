# 设计

顶点与域着色器写两个下标的字节码形状、翻译落点、panfrost 侧的接法（含 vary 缓冲的槽、着色器变体、片段着色器读层号、裁剪距离与剔除距离）、能力位与越界规则。

## 字节码里的形状

`SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex` 在字节码里是带系统值名字的输出声明，通常与普通输出共用同一个寄存器：

```
dcl_output o0.xyzw
dcl_output_siv o1.y, rendertarget_array_index
dcl_output_siv o2.z, viewport_array_index
...
mov o1.y, r0.x
mov o2.z, r0.y
```

- 声明是 `DCL_OUTPUT_SIV`，名字是 `D3D10_SB_NAME_RENDER_TARGET_ARRAY_INDEX`（9）与 `D3D10_SB_NAME_VIEWPORT_ARRAY_INDEX`（8），落点由写掩码给出（示例是 `o1.y` 与 `o2.z`）。两个都是标量，值按整数解释。
- 顶点着色器没有 DDI 签名；域着色器带三段签名，输出签名里这两个系统值各占一条，`Register` 是输出寄存器号、`Mask` 是分量。翻译层对 `DCL_OUTPUT_SIV` 不按签名配对：名字在字节码里，签名只给普通控制点输出用。
- 几何着色器写这两个系统值早已接上（`ShaderTGSI_test.c` 的 `gs_layer_comp` 用例）。顶点与域经过同一条通用分支，没有阶段限制。

## 翻译

| D3D | TGSI | NIR |
|---|---|---|
| `dcl_output_siv o1.y, rendertarget_array_index` | `DCL OUT[<n>], LAYER`，写掩码由声明的分量决定 | `VARYING_SLOT_LAYER`（`int`） |
| `dcl_output_siv o2.z, viewport_array_index` | `DCL OUT[<n>], VIEWPORT_INDEX`，同上 | `VARYING_SLOT_VIEWPORT`（`int`） |

- `ShaderTGSI.c` 的 `translate_system_name` 把两个名字映到 `TGSI_SEMANTIC_LAYER` 与 `TGSI_SEMANTIC_VIEWPORT_INDEX`；`DCL_OUTPUT_SIV` 的通用分支用 `ureg_DECL_output_masked` 按声明的分量建输出，写入按普通输出走。
- `tgsi_to_nir` 把两个语义落成 `int` 输出；`ttn_add_output_stores` 从声明的那一个分量取值（与几何着色器同一分支）。
- 顶点、域、几何三个阶段共用这一段，没有按阶段拒绝的代码。10_0 起要求几何着色器写渲染目标下标；11_1 起要求顶点与域都能写两个下标。

## panfrost 侧

### 顶点程序

- 层号：编译器认 `VARYING_SLOT_LAYER` 输出，把它写进扩展位置 FIFO 的第 2 字节（`bifrost_compile.c` 的 `VARYING_SLOT_LAYER` 一支）。图元描述符的 `Layer index enable` 由绘制接线按着色器输出置位。
- 视口号：Mali 没有视口结构，视口变换由顶点程序自己做。编译器的 `pan_nir_lower_viewport_index`（`pan_nir_lower_viewport_index.c`，Vulkan 驱动与本驱动共用）在写视口号的顶点程序上把 `viewport_scale` 与 `viewport_offset` 两条读换成"按视口号从批次内的视口数组取"；后处理先把视口号的写排在位置的写之前，视口号一定先于两条读算好（见下一条）。本驱动只给出数组地址与条数两个系统值的读法（`pan_shader.c` 的 `panfrost_nir_lower_vs_viewport_sysvals`）。数组恒有 16 条记录，视口号 0～15 取自己的那一条（没设过的槽是全 0 的视口），不小于 16 按 0 号取，见下面的"越界与层数上限"。
- 视口号的值先于两条读算好，但写视口号的那条 `store_output` 的源可能是一条排在两条读之后的 `mov`：后处理在视口变换之后还有两步改动输出写——`pan_nir_lower_noperspective_vs` 把位置之前的输出写都挪到位置的写之后，`pan_nir_lower_store_component` 在每条输出写之前把源重拼成一个向量（单分量时就是一条 `mov`）。本驱动降系统值时先做 `nir_opt_copy_prop`，源是标量的 `mov` 被消掉（顶点着色器、域的硬件变体都是这种）；几何链 rast 段从顶点输出缓冲按四分量读回几何着色器写的值，视口号是其中一个分量，取分量的 `mov` 消不掉。`pan_nir_lower_viewport_index` 在源不先于读时顺着 `mov` 取到它的来源，在第一条读之前取同一个分量，两条读都用它。来源本身也在读之后时（次序被打乱，编译器的缺陷）这条读留成 0 号视口，写一行 `pan: vertex shader <名字>: a viewport scale/offset load is not dominated by the viewport index (compiler output order broken); that load keeps viewport 0`（每进程前 8 次，此后每 64 次一行）。这时视口变换按 0 号视口做，片元阶段仍按视口号取自己的裁剪框：视口号不为 0 的图元画在 0 号视口里，再按自己那一号的框裁，框与 0 号视口不相交时一个像素都不画。
- 不写视口号的程序一条指令都不改，二进制与改前相同。

### vary 缓冲的槽

顶点程序写普通 varying 与片段着色器读普通 varying，偏移都按"固定槽在前、紧排，普通 varying 在后、按 `VAR0` 起的编号排"计算（`bifrost_compile.c` 的 `bi_varying_base_bytes`），两侧各用自己的固定槽掩码。两侧的掩码不同时，按偏移直接读的片段着色器会与顶点程序整体错开；驱动在这种配对下让片段着色器改经描述符读，见下面各条。

- 层号写进位置流，不写 vary 缓冲，不占固定槽；图元编号同样不占。固定槽掩码是 `pan_tess.h` 的 `pan_tess_varying_fixed_mask`，编译器的输出掩码、绘制侧的 varying 描述符与每顶点步长都从这里取。
- 视口号写进 vary 缓冲（编译器按 `VA_SHADER_OUTPUT_VARY` 写），占一个固定槽，与绘制有几个视口无关。
- 裁剪距离（`SV_ClipDistance`，`VARYING_SLOT_CLIP_DIST0` 与 `CLIP_DIST1`）写进 vary 缓冲，占固定槽。写了裁剪距离时片段着色器编进按裁剪距离丢弃的一段，读这两个槽（见下面的"裁剪距离"）。
- 片段着色器读层号时，层号原值的副本占一个固定槽（`pan_tess.h` 的 `PAN_LAYER_COPY_SLOT`，借 `VARYING_SLOT_VIEW_INDEX`），见下面的"片段着色器读层号"。
- 写了剔除距离（`SV_CullDistance`）时，每个剔除距离的插值量占固定槽（`pan_tess.h` 的 `PAN_CULL_INSIDE_SLOT0` 起，借 `VARYING_SLOT_CULL_PRIMITIVE` 与下一槽，每槽 4 个），见下面的"剔除距离"。
- 片段着色器读 varying 有两种取法。`LD_VAR_BUF` 直接按偏移读 vary 缓冲，偏移在编译时按片段着色器自己的输入掩码算；`LD_VAR` 加描述符的取法在绘制时按顶点程序的掩码换算索引与步长（`pan_cmdstream.c` 的 `panfrost_emit_varying_descriptors`，槽号算式是 `pan_tess.h` 的 `pan_varying_buffer_slot`），与顶点一侧总是一致。
- 用 `LD_VAR_BUF` 要同时满足两个条件（`pan_tess.h` 的 `pan_fs_use_ld_var_buf_linked`）：片段着色器只读位置、点大小与前 16 个普通 varying（`pan_fs_use_ld_var_buf`）；光栅化前的最后一个阶段没有写占 vary 缓冲固定槽的输出（片元键 `vs_fixed_varyings`，`pan_fs_vs_fixed_varyings`）。其余情况经描述符读。
- 第二个条件的原因：gallium 的着色器按语义链接，顶点一侧的输出集合与片元一侧的输入集合可以不同。顶点程序写了固定槽（颜色、背面颜色、`TEX0`～`TEX7`、裁剪距离等）而片段着色器只读普通 varying 时，片段着色器按自己的掩码计算的固定槽个数是 0，`LD_VAR_BUF` 读到的槽比顶点程序写的槽低"顶点程序写的固定槽个数"槽。视频合成器（顶点着色器写顶点颜色，颜色矩阵着色器只读取样坐标）与 D3D9（`COLOR0` 是固定槽 `COL0`，`TEXCOORD0`～`7` 是固定槽 `TEX0`～`TEX7`，其余语义是普通 varying；顶点着色器写颜色或纹理坐标、像素着色器只读雾、镜面色或法线）都有这种配对。D3D10/11 的着色器输出按寄存器号翻成普通 varying，只有系统值（裁剪与剔除距离、视口号、层号、图元编号）是固定槽。
- 片元键 `vs_fixed_varyings` 取自光栅化前的最后一个阶段的 CSO 的输出掩码（`pan_context.h` 的 `panfrost_last_vertex_stage_outputs`），只在 v9 起为真。换绑顶点着色器时重选片段着色器的变体并重发片元阶段的状态与 varying 描述符（`pan_shader.c` 的 `panfrost_bind_vs_state`）；换绑几何、域着色器时由绘制路径按缓存的键重选（`pan_cmdstream.c` 的 `panfrost_update_active_prim`）。
- 变体在编译时另加的固定槽不靠这一位，仍由各自的键保证两侧同时成立：视口号由变体键 `multi_viewport`，层号副本由顶点键 `fs_reads_layer`，剔除距离的插值量由片元键 `cull_distance_count`（两侧都按光栅化前的最后一个阶段的剔除距离个数取）。读这些槽的片段着色器本来就经描述符读。裁剪距离由片元键 `clip_plane_enable` 让片段着色器读它；片段着色器不编进裁剪丢弃时由 `vs_fixed_varyings` 对齐。
- 片段着色器读了顶点程序没有写的 varying 时，读到的内容没有定义；顶点程序写了的其余 varying 不受影响。

着色器按两种变体编，变体键是 `multi_viewport`：

| 变体 | 顶点一侧 | 片元一侧 |
|---|---|---|
| 多视口 | 没写视口号时补一条常量 0 的视口号输出，视口号占固定槽 | 读视口号做逐视口裁剪，读 varying 经描述符 |
| 单视口 | 不改 | 不改，只读普通 varying 时用 `LD_VAR_BUF` |

- 选多视口变体的条件（`pan_viewport_array.h` 的 `pan_viewport_multi_variant`）：绘制取的视口槽多于一个，或者光栅化前的最后一个阶段写视口号。光栅化前的最后一个阶段依次取几何着色器、域着色器、顶点着色器中第一个绑定的（`pan_context.h` 的 `panfrost_last_vertex_stage`）。
- 顶点一侧的"光栅化的程序"有三种：顶点着色器、几何链的 rast 段、域的硬件变体。三者都按这个键编（`pan_viewport_array.h` 的 `pan_vs_variant_writes_viewport`）；域的硬件变体的键由 `pan_shader.c` 的 `panfrost_build_vs_key` 给出（与普通顶点着色器同一个入口）。片元阶段逐视口裁剪的框数组在顶点程序写了视口号时取 16 条、按视口号取自己的框，没写时取 0 条、整段跳过（`pan_fs_viewport_scissor_slots`），这时图元只按全部槽的"视口 ∩ 裁剪框"并集裁，不按 0 号视口与 0 号裁剪框裁。因此多视口的绘制里三种程序都要写视口号。
- 只设一个视口而着色器写视口号时也按多视口变体编：视口号已经占了顶点一侧的固定槽，单视口的片段着色器按不含视口号的掩码用 `LD_VAR_BUF` 读，会读到低一槽。只有一个槽时任何视口号都落到 0 号视口，逐视口裁剪取的是 0 号槽的框，与硬件裁剪框相同，画面与单视口变体相同。
- 两个条件都不满足时按单视口变体编，着色器与命令流与只有一个视口时相同。视口槽数跨过 1、或者换绑写（或不写）视口号的着色器时，绘制路径按缓存的键重选变体。
- 活动视口个数只增不减：同一设备画过多于一个视口之后，此后的绘制都按多视口变体编。

### 片段着色器读层号

片段着色器读 `SV_RenderTargetArrayIndex` 时，`tgsi_to_nir` 把它落成 `VARYING_SLOT_LAYER` 的平面读。层号不在 vary 缓冲里，按 varying 读时描述符指向别的槽。D3D 要求片段着色器读到前一阶段写的原值，越界时也不夹（见下面的"越界与层数上限"）；每层帧缓冲描述符的 `frame_argument` 给的是夹过的层号，片段着色器因此不读它。

- 光栅化前的最后一个阶段在片段着色器读层号时（顶点键 `fs_reads_layer`，取值是 `pan_context.h` 的 `panfrost_fs_reads_layer`）把层号原值另写一份到 `PAN_LAYER_COPY_SLOT`（`pan_tess.h` 的 `panfrost_nir_store_layer_copy`）：每条层号写之后跟一条副本写，取同一个值；没写层号的程序写常量 0。顶点着色器、几何链的 rast 段与域的硬件变体都按这个键编；换绑片段着色器时 `panfrost_bind_fs_state` 重选顶点着色器的变体，rast 段与域的硬件变体在每次绘制时按键取。
- `pan_tess.h` 的 `panfrost_nir_lower_fs_layer_input` 在编片段着色器变体时（算固定槽掩码之前）把层号读换成副本的平面读，输入掩码去掉层号、加上副本的槽。只用于 v9 及以后，写副本的一侧同一条件。
- 副本的槽在两侧的固定槽掩码里，片段着色器读了固定槽，不用 `LD_VAR_BUF`，经描述符读普通 varying，两侧对齐。
- 副本是整数 varying，按平面读，与 D3D 要求的常量插值相同。跨过每 8 层一个 tiler 描述符的分界时，读到的仍是前一阶段写的值。

### 裁剪距离

D3D10 起着色器声明的 `SV_ClipDistance` 都生效，光栅状态没有打开位；Mali 没有裁剪距离的硬件裁剪，panfrost 在片段着色器里按插值后的裁剪距离丢弃小于 0 的片元（`nir_lower_clip_fs`，`pan_shader.c` 的片元分支）。

- 片元键 `clip_plane_enable` 取 `pan_context.h` 的 `panfrost_fs_clip_plane_enable`：光栅状态打开了位时按打开的位（D3D9 的 `D3DRS_CLIPPLANEENABLE`）；一位都没打开（D3D10/11，`Rasterizer.cpp` 填 0）时，光栅化前的最后一个阶段写的裁剪距离（NIR 的 `clip_distance_array_size`）全部生效。规则与 gallium draw 模块的 `draw_cliptest_tmp.h` 相同。
- 编进丢弃的片段着色器读裁剪距离的固定槽，读普通 varying 改经描述符，与写裁剪距离的顶点程序对齐。不编进丢弃时片段着色器只读普通 varying、用 `LD_VAR_BUF`，按不含裁剪距离的掩码读低一槽。
- 光栅化前的最后一个阶段换成写（或不写）裁剪距离的着色器时光栅状态不变，绘制路径按缓存的键重选片段着色器的变体（`pan_cmdstream.c` 的 `panfrost_update_active_prim`）。
- 裁剪与剔除距离的个数与合并编号由 d3d10umd 按（寄存器号，分量）求：先编全部裁剪分量，再编全部剔除分量，与它们在寄存器里的先后无关（`ShaderTGSI.c` 的 `struct Shader_clip_cull`，见[着色器模型 4.0 与 4.1 › 裁剪距离与消隐距离](../../../d3d-umd/shader-translation/sm4/design.md)）。
- 读裁剪与剔除距离的阶段（几何、外壳、域与像素着色器）都按寄存器号读上一阶段另写的 `GENERIC[#]`（`VARYING_SLOT_VAR0 + #`），不读 `CLIP_DIST0/1`：阶段之间按寄存器号直接对接，读者的输入签名可以只含上游距离寄存器中的一部分，按它求的合并编号会与上游对不上，规则见上面同一文档。外壳的控制点输出也把距离寄存器当普通的 `GENERIC[#]` 交给域。另写份在光栅化变体里按片段着色器读的 `GENERIC` 保留。编进丢弃的片段着色器变体在调 `nir_lower_clip_fs` 之前先做一次死代码消除并删掉 `nir_lower_io` 之后残留的输入变量，删后 lowering 自己按本驱动的 vec4 形状建裁剪输入。

### 剔除距离

`SV_CullDistance`（着色器翻译一文称消隐距离）的规则：某个剔除距离在图元的全部顶点上都小于 0 时整个图元丢掉，有一个顶点不小于 0 就照画，不按插值裁；NaN 按"在外"算（D3D11.3 功能规范第 15.4.2、15.4.3 节，原文见[着色器模型 4.0 与 4.1 › 裁剪距离与消隐距离](../../../d3d-umd/shader-translation/sm4/design.md)）。剔除距离的原值与裁剪距离同在 `CLIP_DIST0/1`（gallium 的合并编号，裁剪距离在前），两个分量个数由 `tgsi_to_nir` 按 `NUM_CLIPDIST_ENABLED` 与 `NUM_CULLDIST_ENABLED` 直接填进 NIR；panfrost 一侧不再改写 TGSI（早期为绕过 `tgsi_to_nir` 不认剔除个数的改写已删）。

- 光栅化的程序（顶点着色器、几何链的 rast 段、域的硬件变体）另写每个剔除距离的"在内"插值量：不小于 0 为 1.0，否则 0.0（`pan_tess.h` 的 `panfrost_nir_store_cull_inside`）。第 i 个剔除距离在 `PAN_CULL_INSIDE_SLOT0 + i / 4` 槽的第 i % 4 个分量，每个槽在程序出口写一次、分量从 0 起（bifrost 按槽的起点写）。原值不动，像素着色器读 `SV_CullDistance` 读到的仍是插值后的原值。
- 片段着色器按"插值量为 0 且屏幕空间两个方向的导数都为 0"丢弃片元（`pan_tess.h` 的 `panfrost_nir_lower_fs_cull`）。插值量在图元内处处为 0 等价于全部顶点都在外；有正有负的图元插值量只在边上为 0，那里的导数不为 0，片元照画。插值按透视：全部顶点为 0 时处处精确为 0。这一段插在程序最前面，导数在裁剪距离、逐视口裁剪等任何丢弃之前算。做法与 asahi 的 `agx_nir_lower_cull_distance.c`、PanVK 的 `panvk_clip_cull.c` 相同。
- 要判的个数取光栅化前的最后一个阶段写的剔除距离个数，与裁剪距离合计至多 8 个分量（`pan_context.h` 的 `pan_cull_inside_count`、`panfrost_fs_cull_distance_count`）。写插值量的一侧与片元键 `cull_distance_count` 用同一个取法，两侧同时多出或都没有插值量的固定槽。与光栅状态无关：D3D 没有剔除距离的打开位。
- 光栅化前的最后一个阶段换成写（或不写）剔除距离的着色器时，绘制路径按缓存的键重选片段着色器的变体（`pan_cmdstream.c` 的 `panfrost_update_active_prim`）。
- 选片段着色器而不选几何链：几何链（poly 的计算程序）只在绑了几何着色器或细分接流输出时才走，为剔除距离给普通绘制换成几何链要多一趟计算派发与输出缓冲；片段着色器一侧只多一到两个固定槽和每个距离几条指令。代价：被剔除的图元仍然光栅化，片元在片段着色器里丢弃。

### 域程序

- 域的硬件变体由 `poly_nir_lower_tes(…, true)` 改写成硬件顶点程序（`info.stage` 换成 `VERTEX`、置 `tes_poly`），之后走上面顶点程序那一条路：层号进扩展位置 FIFO，视口号按号取视口参数。
- 硬件变体的编译键与普通顶点着色器同一个入口取（`pan_shader.c` 的 `panfrost_build_vs_key`，经 `pan_context.h` 的 `panfrost_vs_key_link` 填三项）：多视口的绘制里域没写视口号时补常量 0 的视口号，片段着色器读层号时写层号的副本，另带片段着色器的 noperspective 输入掩码。键里另有寄存器另写份的去留（`mirror_strip`）；整份键与点模式、补丁号输出一起进变体缓存的键（`pan_tess.h` 的 `struct panfrost_tes_hw_variant`）。
- 域的软件变体（细分接几何着色器或流输出时用）把输出写进顶点输出缓冲。`poly_nir_lower_vs_before_gs` 按 `outputs_written` 排每一行，两个系统值各占一行，行号按位序算。

### 内部直通几何着色器

域着色器直接写流输出时，驱动用 `nir_create_passthrough_gs` 生成一个内部直通几何着色器，把域的输出原样搬成几何着色器的输出。这个助手在遍历前一阶段的输出时跳过 `VARYING_SLOT_LAYER` 与 `VARYING_SLOT_VIEW_INDEX`；`VARYING_SLOT_VIEWPORT` 本来就会搬，驱动仍把它一起改名，是为了让两个输出共用同一条临时槽路径。

驱动在 `pan_gs.h` 的 `panfrost_gs_tess_so_nir` 里补：

1. 克隆域的 NIR，把两个输出的位置临时改名到空闲的通用槽（从 `VARYING_SLOT_VAR0 + 31` 往下找，避开域写过的槽），同时改 `outputs_written`。这样助手把它们当普通输出建逐顶点输入与输出。
2. 调 `nir_create_passthrough_gs` 生成直通程序。
3. 把生成程序上这两个临时槽的输入、输出变量改回 `VARYING_SLOT_LAYER` 与 `VARYING_SLOT_VIEWPORT`，再 `nir_shader_gather_info` 重收输出掩码。
4. 抄前一阶段的裁剪与剔除距离个数（`pan_gs.h` 的 `panfrost_gs_passthrough_copy_distances`）：两个个数在 `shader_info` 里，助手只按输出变量建输入输出，不抄；`CLIP_DIST0/1` 原样搬，个数不抄时为 0，直通程序作为光栅化前的最后一个阶段时片元一侧的裁剪与剔除就按 0 个取。

- 临时槽的输入类型是 `int[6]`（助手的逐顶点数组），`nir_lower_io` 之后落成 `load_per_vertex_input`；驱动按域的 `outputs_written` 算行号，与域软件变体写的那一行对齐。
- 生成后的程序与应用的几何着色器走同一套 `poly_nir_lower_gs`：层号由 rast 段写进扩展位置 FIFO，视口号作为 varying 交给片元阶段的逐视口裁剪。两个整层选择对同一图元的所有顶点是同一个值，poly 的 rast 段每图元写一次。
- 域把 32 个通用槽都写满时找不到空闲槽，`panfrost_gs_tess_so_nir` 回 `NULL`，`pan_gs.c` 的 `panfrost_gs_tess_passthrough` 写原因并整笔不画。带这两个系统值的输出签名最多 32 条，实际到不了这里。
- 顶点着色器写外部内存时也走内部直通几何着色器（`panfrost_gs_passthrough_from_vs`），同一套改名与还原也接在那里。

## 能力位

- 类型 152（`D3DWDDM2_0DDICAPS_D3D11_OPTIONS3`）的结构只有一个 `BOOL`：`VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` `[SDK: um/d3d10umddi.h:7590-7593]`。本驱动按屏能力回答：几何模拟开着（缺省）且屏按硬件回答时回 `TRUE`；`RK_GS=0` 或软件屏（`RK_D3D10_SW=1` 且不是 `pan10` 仿真，同类型 136 的判定）时回 `FALSE`。判定是 `UmdPolicy.h` 的 `VpRtIndexFromAnyShaderSupported`。
- 回答取自屏能力的同一条件，但不建屏：`GetCaps` 在建设备之前调用，这时还没有屏。`pan_screen.c` 的条件是"v10 且 `RK_GS` 不为 `0`"；本驱动只装在 RK3588（Mali-G610，v10）上，架构一项恒满足，于是只看开关。开关的读法（只有字符串 `0` 关闭）由 `X3Smoke.cpp` 的 `d3d10umd_rk_gs_enabled` 给出，功能等级预核也用它，两处不会分叉。回答 `FALSE` 时写一行原因（每进程一次），见[参考](reference.md)的"日志"。
- 运行时的询问判据：接口序号大于 7（2.1 起），或序号为 7（2.0）且构建号不小于 7。本驱动报的 2.0 是构建 9，2.1 起序号都大于 7；2.0 起的每一档都满足，1.3 及以下运行时不查询这一项。判据与接口版本的对应见 [WDDM 2.x 接口表 › 运行时判据](../ddi-2-x/design.md) 的类型 152 一行，纯函数是 `UmdPolicy.h` 的 `VpRtIndexFromAnyShaderQueried`。
- 应用侧看到的 `D3D11_OPTIONS3::VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 还要求功能等级 11_1；驱动在 2.0 起的接口档回答，运行时按等级取舍。
- panfrost 的两个屏能力 `vs_layer_viewport` 与 `tes_layer_viewport` 在 v10 且几何模拟开着时报真，与 `max_viewports` 同一条件：细分链与多视口都在这个条件下，几何模拟关闭时多视口只报 1。

## 越界与层数上限

### D3D11 的规则

- 视口号：`ViewportArrayIndex` 按 32 位无符号整数解释，有意义的取值是 0 到 n−1（n 是允许的视口个数 16）；超出 [0..n−1] 的值按 0 号选视口（与裁剪框）。像素着色器读 `ViewportArrayIndex` 时，读到的是前一阶段写的原值，不夹，越界也一样。原文："Values outside [0..n-1] are treated as 0 for indexing viewports. Should the Pixel Shader input "ViewportArrayIndex", whatever value "ViewportArrayIndex" was given shows up unmodified/unclamped in the Shader (even if out of [0..n-1] range)." `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13485-13488]`（D3D11.3 功能规范第 15.8.1 节）
- 0 到 15 之内、但没有设过的视口：没有设过的视口各项都是 0（"If a Viewport has not been set, then the default is a Viewport with all extents 0"）`[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13418]`（第 15.6 节）；视口的 x/y 范围总是隐含一次裁剪（"There is always an implicit scissoring by the Viewport x/y extents … rendering will never touch any area outside the Viewport's x/y extents" `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13413-13415]`）：选到这样的视口的图元一个像素都不画。上面"超出 [0..n-1] 按 0 号"的 n 是允许的视口个数 16，不是设过的个数。没有设过的裁剪框为空（"The default Scissor Rectangle is an empty Scissor Rectangle: {0,0,0,0}" `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13471-13472]`，第 15.7 节）。电脑 WARP 实测：设 4 个视口，几何着色器写 4、7、8、15 时一个像素都不画，写 16 时画在 0 号视口（探针 `opt_vp_unset` 与 `opt_vp16`）。
- 渲染目标层号：`renderTargetArrayIndex` 按 32 位无符号整数解释；超出绑定为渲染目标的资源数组时画到第 0 层；像素着色器读到的是原值，不计选层时的夹取。原文："If the value written to "renderTargetArrayIndex" is out of range of the particular resource array that is set as a RenderTarget, the 0-th RenderTarget is used. If the renderTargetArrayIndex value is input to the Pixel Shader, it arrives unmodified, not incorporating any clamping that occurred in selecting which of the available Array slices as the RenderTarget." `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13761-13763]`（第 15.15 节）
- 上面的原文写的是几何着色器写这两个值。本机的规范副本没有写顶点与域着色器（`VPAndRTArrayIndexFromAnyShaderFeedingRasterizer`）写越界值时的规则，Windows SDK 头文件也没有；搜过的词：`AnyShaderFeedingRasterizer`、`ViewportArrayIndex`、`renderTargetArrayIndex`、`out of range`，目录：`ext-src/d3d11-functional-spec/`、`um/d3d11.h`、`um/d3d10umddi.h`、本仓库 `docs/`。WARP 的表现：顶点着色器写越界层号时与几何着色器相同（画到第 0 层，像素着色器读到原值）；顶点着色器写不小于 16 的视口号时，全屏三角只画出 0 号视口格子里的一部分，落在 NDC 之内的三角一个像素都不画，与几何着色器的规则不同（电脑 WARP 实测）。探针的顶点着色器一段因此只写范围内的视口号。

### 本驱动的处理

- 视口号不小于 16 时按 0 号视口与 0 号裁剪框取；0 到 15 取自己的槽（`pan_viewport_array.h` 的 `pan_viewport_array_index`，着色器两侧比较的上界都是数组条数 16；片元阶段的逐视口裁剪同一条规则）。顶点阶段的视口数组与片元阶段的框数组恒有 16 条，每个槽取各自那一套状态的同号槽（`pan_viewport_slot_state`），不按设过的个数夹。
- 没设过的槽是 D3D 的缺省值：上下文建时两套状态清零，前端把视口改少时运行时按 `ClearViewports` 把多出的槽清零（`Rasterizer.cpp`）。选到这样的槽时，视口记录全 0、顶点全落在一点上，图元没有面积；片元阶段这一槽的框为空，片元全部丢掉；硬件裁剪框的并集不含它（框为空的槽不参与并集）。一套状态从没设过（个数为 0）时各槽都取 0 号槽，与只有一组状态时相同。
- 视口号写进 vary 缓冲的是原值；按号取视口参数与裁剪框时另算夹过的号，不改写输出，像素着色器读到原值。
- 层号不小于本批帧缓冲层数（`panfrost_batch::layer_count`，按 32 位无符号数比较）时，光栅化的程序把写进位置流的层号换成 0（`pan_tess.h` 的 `panfrost_nir_clamp_layer_output`，层数是系统值 `PAN_SYSVAL_LAYER_COUNT`）。不夹时编译器只取低 8 位写进位置流，257 落到第 1 层；不小于层数的层号不在任何一个 tiler 描述符的层范围里，图元不落到任何一层 `[推断]`（每 8 层一个 tiler 描述符的分法靠 tiler 丢掉范围外的图元）。像素着色器读层号原值的副本（见上面的"片段着色器读层号"）。
- 层号字段只有 8 位，一个批最多 256 层：绑定的视图超过 256 层时只绑前 256 层，`pan_cmdstream.c` 的 `panfrost_log_layer_limit` 每进程写一行原因（视图的层范围与实际层数）。层数换算与上限在 `pan_viewport_array.h` 的 `pan_layer_count_cap`；比较的上界是夹过的层数，第 256 层起的层号也换成 0。
- 层数为 1 时帧缓冲描述符与 tiler 描述符都只有一份，命令流与改前相同。

## 出错时的处理

| 情形 | 结果 |
|---|---|
| 域写 `SV_PrimitiveID` 且带流输出 | 直通程序逐顶点搬来源写过的全部输出，含 `SV_PrimitiveID` 与两个整层选择，建状态成功（直通生成器与 poly 胶水移到共用编译器之后） |
| 域写两个整层选择且带流输出 | 由直通程序补搬，建状态成功 |
| 域写满 32 个通用槽且要补搬 | 直通程序无法创建，写原因 `no free generic varying slot to carry it`，整笔不画 |
| 视口号越界 | 不小于 16 时按 0 号视口与 0 号裁剪框取，像素着色器读到原值，不写日志（D3D 的规则） |
| 视口号选到没设过的视口 | 0 到 15 之内、不小于设过的个数：图元一个像素都不画，不写日志（D3D 的规则：没设过的视口各项为 0） |
| 层号越界 | 画到第 0 层，像素着色器读到原值，不写日志（D3D 的规则）；超过 256 层时每进程写一行只绑前 256 层的原因 |
| 层号夹取或逐视口裁剪要的系统值格不够 | 写原因 `layer clamp needs one free sysval slot` 或 `per-viewport scissor needs two free sysval slots`（限次），这一项不做 |

- 建着色器与建状态的入口只报 `E_OUTOFMEMORY`，原因写在用户态驱动日志里。

## 分层批的增量渲染

分层批的普通帧缓冲描述符每层一份；每 8 层共用一个 tiler 描述符，每个描述符存本段的层数与负的起始层偏移。批尾按层发片元任务，再逐个 tiler 描述符回收已完成堆块。

tiler 堆在批中途用满时，固件调用 CS 异常处理程序。OOM 上下文在尾部保存 FIRST、MIDDLE 两张每层 FBD 指针表、层数和 tiler 描述符数。处理程序读 OOM 次数：第一次取 FIRST 表，此后取 MIDDLE 表；逐层从表中取带标记的 FBD 指针，发 `RUN_FRAGMENT` 并等片元完成；再逐个 tiler 描述符回收堆块，清多边形链表与完成指针，最后清纹理缓存。每次调用后次数加一。

备用描述符各层连续排布，每份按 64 字节对齐。三份描述符与批尾的选择如下：

| 描述符 | 清屏 | 预载 | 写回 | 使用位置 |
|---|---|---|---|---|
| FIRST | 沿用正常描述符的设置 | 沿用正常描述符的设置 | 所有颜色与深度模板都写回 | 第一次进入处理程序 |
| MIDDLE | 关闭 | 有效颜色、深度与模板都打开 | 所有颜色与深度模板都写回 | 第二次及以后进入处理程序 |
| LAST | 与 MIDDLE 相同 | 与 MIDDLE 相同 | 恢复用户设置的丢弃标志 | OOM 次数非 0 时的批尾片元任务 |
| 普通描述符 | 正常描述符的设置 | 正常描述符的设置 | 正常描述符的设置 | OOM 次数为 0 时的批尾片元任务 |

MIDDLE 的预载或清屏设置变化时重新生成 pre/post 帧着色器 DCD，LAST 沿用这份 DCD。FIRST、MIDDLE 的每层表项与批尾的 LAST 指针都由 `pan_ir_fbd_layer` 生成，保留帧缓冲指针低 6 位的类型、扩展与渲染目标数标记。批尾逐层读同一个 OOM 次数：为 0 用本层普通描述符，非 0 用本层 LAST。

`pan_emit_fbd` 生成描述符时会改写渲染目标的 `crc_valid`。正常描述符假设批尾走普通路径，备用描述符假设中间执行过增量渲染，两者必须从同一份批开始状态出发。生成三份备用描述符前恢复正常描述符生成前的状态；批完成后，实际使用哪条路径要到 GPU 执行时才知道，因此最终 CRC 状态取普通路径与 LAST 路径的交集，只有两边都有效才保留有效。这样下一次最多多写一次，不会读取尚未生成的 CRC。

- 交集对每个有绘制的批都取：任何有绘制的批都可能在执行中用满 tiler 堆，提交时无法判断本批是否走增量渲染。
- 颜色渲染目标都不带丢弃标志的批，交集与普通路径的结果相同，不减少事务消除。原因：`pan_select_crc_rt` 只看视图、丢弃标志、CRC 是否有效与绘制范围是否整帧；FIRST 只改丢弃标志，选出的渲染目标与写出的有效位同普通描述符；MIDDLE 与 LAST 从 FIRST 的结果出发，已有效的保持有效，无效的因为不清屏也不会变有效。
- 有颜色渲染目标带丢弃标志的批，FIRST 与 MIDDLE 可能选到被丢弃的那个渲染目标并把其余的置无效，交集比普通路径少；这时下一批对该渲染目标多写一次整帧。

### 增量渲染的诊断

OOM 上下文的次数由 GPU 在处理程序里递增，批执行完才是最终值。驱动在读到非 0 的次数时写一行 `panfrost: tiler OOM: batch … ran the incremental-rendering handler …`（格式与限次规则见[测试](testing.md)的"tiler 堆缩小的板上判据"）。

- 提交路径不为读次数而等 GPU。`pan_csf.c` 的 `csf_submit_batch` 提交成功后调 `csf_oom_report_defer`，把本批的完成点（上下文栅栏的点）、批序号与 OOM 上下文的 CPU 地址记进上下文的待读队列（`pan_ir_fbd.h` 的 `pan_ir_oom_report_queue`），随后调 `csf_oom_reports_reap` 取出完成点已经到达的记录、读次数。读栅栏的当前值是一次内存读，没有内核调用。
- OOM 上下文在批内存池里，批收尾时池的 BO 放回缓存。每条记录另持有所在 BO 的一份引用，读完次数才释放，因此读到的内存不会被别的批复用。
- 一批的行在它之后的某一次提交时写出；上下文销毁或重建时（`csf_cleanup_context` 等到全部提交执行完之后）把余下的记录读完。等待因设备丢失而失败时不读，只释放引用。
- 队列有 256 条。GPU 落后提交超过 256 批时最旧一条不再读，写 `panfrost: tiler OOM: batch <序号> left the report queue unread …`（第一次与此后每 256 次各一行）。
- 调试开关 `PAN_MESA_DEBUG=sync` 或 `trace` 让提交路径等本批执行完，本批的行在提交时当场写出。
- 不等 GPU 的原因：每个有绘制的批都带 OOM 上下文，逐批等待使 CPU 建下一批与 GPU 执行上一批不能同时进行。开发板实测：D3D9 的 Unigine Tropics（x86）运行 300 秒，逐批等待时交帧 2304 次，不等待时 3328 次。

CS 循环使用独立的循环寄存器，不占片元 staging 寄存器或只读 OOM 上下文寄存器。层数与描述符数量由同一批的层数换算，最多 256 层。

### 增量渲染期间的挂起

缩小 tiler 堆第一次上板时，九层的批在增量渲染中两次停住（开发板实测）：堆到上限时内核回 0 块，固件调本节的处理程序，同一批在 ARM64 上处理程序运行 13 次后完成；x64 与 x86 各有一次在回 0 块之后 379 µs、116 µs 被系统的抢占挂起，恢复后组再没有进展，约 2 s 后系统复位节点，探针报 `dut removed after opt_rtidx_ir` 与读回 `0x887a0005`。处理程序、备用描述符与报告队列不变：问题在挂起的时刻，由内核在回复 TILER_OOM 前后暂缓 CSG SUSPEND，见[槽位调度的设计](../../../kmd/scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"；回归切片与四种暂缓做法的开发板读数见[测试](testing.md)的"tiler OOM 回复前后挂起暂缓的回归"。
