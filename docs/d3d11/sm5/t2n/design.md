# TGSI 到 NIR 的补充的设计

本文件写 `tgsi_to_nir` 补充部分的工作原理、流程、约束与设计选择。

## 概述

上游的 `tgsi_to_nir` 只服务 OpenGL 一类前端。D3D 前端发出的内存、原子、`MEMBAR` 与插值形式它不认，本项目按机制逐段补上。

合并的做法分三类：

| 类别 | 做法 | 例子 |
|---|---|---|
| 本项目没有、virtio-win-mesa（vw）有的机制 | 整段移植 | 原子操作码的映射、共享内存的读写与原子、`ttn_barrier` 的共享内存范围、声明的输入与输出变量 |
| 本项目已有更全的实现 | 不合，保留本项目的写法 | 采样、switch、几何着色器 |
| 属未翻译的阶段 | 部分合入 | 外壳与域的补丁变量、声明（输入与输出变量）、细分因子与域坐标已合入；裁剪距离、接口、外壳四个阶段的折叠仍不合 |

SM4 路径不变：59 个开发板取的 dwm 着色器重放，`bin_hash` 与基线逐个相同。

依赖的原因：

- 依赖 `D11-SM5-CS`：组内共享内存与 `sync` 的 TGSI 由它发出。没有它时，本模块的共享内存与屏障分支没有输入，无法在开发板上验证。
- 依赖 `D11-SM5-UATOM`：图像与着色器缓冲上的原子由它发出。没有它时，本模块的原子分支没有输入，无法在开发板上验证。
- 依赖 `D11-SM5-ULOAD`：图像取数与缓冲尺寸查询由它发出。没有它时，`image_load` 与 `image_size` 的落地无法在开发板上验证。

## D11-SM5-T2N-MEM 内存指令

### 触发条件

`ttn_emit_instruction` 读到 `LOAD`、`STORE`、`RESQ` 时进入 `ttn_mem`。

### 流程

1. 按操作码取资源号与地址源。`LOAD`、`RESQ` 与原子取源 0；`STORE` 取目的 0。
2. 按资源所在的文件分三支：`TGSI_FILE_BUFFER`、`TGSI_FILE_MEMORY`、`TGSI_FILE_IMAGE`。
3. 缓冲：`LOAD` 与 `STORE` 落成 `load_ssbo` 与 `store_ssbo`，10 条原子落成 `ssbo_atomic` 与 `ssbo_atomic_swap`（见下一节）。
4. 共享内存：声明时不建变量，源操作数只取编号。`LOAD` 与 `STORE` 落成 `load_shared` 与 `store_shared`，按字节偏移访问，`base` 设 0。
5. 图像：落成 `image_deref_load`、`image_deref_store`、`image_deref_size` 与两种原子。维度、是否数组与格式分别写进 `image_dim`、`image_array`、`format` 三个常量下标，另写访问方式与数据类型。
6. 图像 intrinsic 插进控制流之后换成下标形式（`ttn_image_index_form`）。下标常量要在取数指令之前建，否则游标插入会把常量排到指令之后，破坏 SSA 的支配关系。

### 约束

- 共享内存的声明不建变量。TGSI 的声明没有长度字段，本模块不知道声明了多少字节。因此，`shared_size` 按 D3D 每组共享内存的上限 32768 写。按上限写挡不住越界：偏移不小于 32768 的访问照样越过本组的共享内存。D3D 规定越界只让本组共享内存的内容未定义，不能写到别的线程组。知道声明总长的前端可以在翻译之后改写 `shared_size`，同时须把动态偏移限在总长之内。
- `ttn_get_src` 的资源文件表要含 `TGSI_FILE_MEMORY`。下标间接返回错误，不回退成断言。
- `RESQ` 的分量数按维度的坐标分量计算，数组再加一。缓冲图像的 `RESQ` 必须是 1 个分量：panfrost 的系统值按分量数推维度，是 4 就断言失败（`pan_cmdstream.c`）。
- 缓冲与组内共享内存上的 `RESQ` 返回错误。资源操作数不是缓冲、共享内存或图像，或带相对下标时同样返回错误。这几项在解析之前由输入校验查出（见 `D11-SM5-T2N-CHK`），`ttn_mem` 里的断言与 `UNREACHABLE` 只防翻译器自身的错误。
- 图像、缓冲、采样器与采样视图的声明两边写法相同，没有可合的增量。本模块只补 `TGSI_FILE_MEMORY` 一项。
- 缓冲图像的 `image_load`、`image_store` 与 `image_texel_address` 在 panfrost 上由 `lower_buf_image_access` 换成纹素地址加内存读写（`bifrost_compile.c`）。该 pass 只认非 deref 的 intrinsic。因此，第 6 步必须做。

## D11-SM5-T2N-ATOM 原子与屏障

### 触发条件

`ttn_emit_instruction` 读到 10 条原子、`BARRIER` 或 `MEMBAR` 时进入本节。

### 流程

1. `ttn_atomic_op` 把 10 条 TGSI 原子换成 NIR 的原子操作，一一对应。这 10 条是 `ATOMUADD`、`ATOMXCHG`、`ATOMCAS`、`ATOMAND`、`ATOMOR`、`ATOMXOR`、`ATOMUMIN`、`ATOMUMAX`、`ATOMIMIN`、`ATOMIMAX`。
2. 缓冲上的 `ATOMCAS` 落成 `ssbo_atomic_swap`，其余落成 `ssbo_atomic`。比较值在 `src[2]`、写入值在 `src[3]`。
3. 共享内存上的原子落成 `shared_atomic` 与 `shared_atomic_swap`。
4. 图像上的原子落成 `image_deref_atomic` 与 `image_deref_atomic_swap`，只出一个分量，与写掩码无关。
5. `ttn_barrier` 写工作组的执行范围与内存范围，语义是获取释放。
6. `MEMBAR` 的源 0 是位掩码，必须是立即数。只有 `TGSI_MEMBAR_THREAD_GROUP` 给工作组执行范围；`TGSI_MEMBAR_SHARED` 加 `nir_var_mem_shared` 与工作组内存范围；`TGSI_MEMBAR_SHADER_BUFFER`、`TGSI_MEMBAR_ATOMIC_BUFFER` 加 `nir_var_mem_ssbo`、`nir_var_mem_global` 与设备内存范围；`TGSI_MEMBAR_SHADER_IMAGE` 加 `nir_var_image` 与设备内存范围。

### 约束

- 执行范围只跟 `TGSI_MEMBAR_THREAD_GROUP`：D3D11 功能规范 22.17.7 里只有 `sync` 的 `_t` 是线程组同步，`_g`、`_u` 只是内存栅栏，`_t` 不得放在动态流控制里。D3D10 前端只对 `_t` 发 `TGSI_MEMBAR_THREAD_GROUP`。panfrost 对不带执行范围的屏障只发调度屏障，组内共享内存的可见性由它保证（`bifrost_compile.c` 的 `nir_intrinsic_barrier` 一支）。
- 内存类别与 GLSL 到 NIR 的 `memoryBarrierBuffer`、`memoryBarrierImage` 相同 `[参考: mesa/src/mesa-26.0.8/src/compiler/glsl/glsl_to_nir.cpp:1553-1561]`。UAV 的纹理与有类型缓冲在 NIR 里是 `nir_var_image` 变量，原始与结构化缓冲是 `nir_var_mem_ssbo`。
- `MEMBAR` 的位可以组合，落成一条屏障。TGSI 没有作用域位，D3D 的组内范围也按设备范围发，是保守的过度同步。
- `ttn_barrier`（`BARRIER`）的 `memory_modes` 必须含 `nir_var_mem_shared`，否则工作组内的读可能越过屏障。
- 共享内存的偏移单位是字节。三种资源上不相配的操作码在解析之前由输入校验回错，分支里的默认情形不会走到。

## D11-SM5-T2N-INTRP 插值、覆盖输入与属性

### 触发条件

读到三条 `INTERP_*`、覆盖输入的系统值、`TGSI_PROPERTY_FS_EARLY_DEPTH_STENCIL`、两个细分因子属性，或像素着色器读位置输入（`TGSI_SEMANTIC_POSITION`）时进入本节。

### 流程

1. `ttn_interp_deref` 处理 `INTERP_CENTROID`、`INTERP_SAMPLE`、`INTERP_OFFSET` 三条。它要求阶段是像素、源 0 是输入寄存器的直接下标，且该输入声明成四分量向量。
2. 声明成 flat 的输入在每个采样位置同值，直接取原值。
3. 其余按质心、按采样号或按偏移插值。偏移在 NIR 里是二分量的向量，只取 `.xy`。
4. 源上的 swizzle、取负与取绝对值作用在插值结果上，不作用在顶点的值上。
5. 覆盖输入的系统值落成 `load_sample_mask_in`。覆盖输出的语义落成 `FRAG_RESULT_SAMPLE_MASK`。
6. 提前深度测试的属性落成 `info.fs.early_fragment_tests`。
7. 两个细分因子属性本身只留空分支。它们是给翻译器的指示，NIR 里没有对应字段，真正消费它们的是外壳写因子的那一步（下面第 9 到 13 条）。
8. 属性枚举加在 `TGSI_PROPERTY_SEPARABLE_PROGRAM` 之后。名字表按同一顺序加。
9. 细分因子的上限：`TGSI_PROPERTY_TCS_TESS_FACTOR_MAX` 里存的是 `dcl_hs_max_tessfactor` 的浮点位形。取出后按 D3D 的范围 1 到 64 校验，越界或没写按 64。写因子时按上限夹一次，NaN 原样保留：D3D11 细分器裁掉外边因子为 NaN、0 或负数的补丁，poly 细分器按 `!(因子 > 0)` 判，NaN 同样被裁。Mali 的 `fmin` 取非 NaN 的一边，当直接 `fmin(NaN, 上限)` 时得上限，补丁不会被裁：开发板实测探针 `tess_cull` 的 NaN 补丁读成 64，出了几何。因此夹取写成 `bcsel(isnan(x), x, fmin(x, 上限))`。
10. 取 2 的幂：`TGSI_PROPERTY_TCS_TESS_FACTOR_ROUND_TO_POW2` 置位时，先按 `[1, max]` 夹住，再算 `exp2(ceil(log2(x)))`，取完再按 max 夹一次；非正的因子落成 0。D3D10 前端的外壳不发这个属性：D3D11 细分器把 2 的幂划分当作整数划分（见[外壳着色器的阶段](../hull/design.md)的声明段约束）。这一步留给发这个属性的其它 TGSI 来源。
11. 外壳的输出写见 `D11-SM5-T2N-OUT`：每次写都直接落成输出变量上的 `store_deref`，收尾不再存。
12. 外壳按控制点读输出（`vocp[cp][reg]`）：控制点下标在 TGSI 源操作数的维度里，落成输出变量数组上的一层下标（`load_deref`），与控制点输出的写法同一边。`nir_lower_io` 之后是 `load_per_vertex_output`，poly 的改写再换成从 tess 参数缓冲的逐顶点输出区读（`poly_nir_lower_tcs` 把 `load_per_vertex_output` 落成读 tess 参数缓冲）。没有控制点下标、或输出寄存器带相对下标时回错（原因见约束里那一条）。
13. 补丁变量：`TESSINNER`、`TESSOUTER` 的输出与输入都是紧凑的标量数组（外 4、内 2），`PATCH` 是补丁级 vec4。读细分因子时（域读因子输入、外壳合并阶段读分叉阶段写出的因子输出）由 `ttn_load_tess_levels` 把标量数组逐元素拼回一个四分量向量，内因子的后两个分量补 0，再套 TGSI 的 swizzle；外壳带相对下标的因子读取一个元素（元素号 = 下标 + 寄存器在声明里的偏移，夹到界内）复制成四分量，与带下标的因子写对称。D3D11 功能规范 22.3.10 允许合并阶段把分叉阶段写出的补丁常量声明成 `vpc#` 输入读取。读其他补丁输入直接载入 vec4；`TESSCOORD` 落成 `load_tess_coord`。
14. 控制点与顶点下标由 `ttn_vertex_index` 一处求：几何着色器的输入顶点、外壳与域的输入控制点、外壳读写输出控制点都经它。常量下标越过 NIR 数组的长度回错并写下标；动态下标夹到最后一个元素。外壳与域的输入数组按 D3D 的上限 32 个控制点声明，动态下标另夹到 `load_patch_vertices_in` 减一，越界的下标读到本补丁的最后一个控制点，不读别的补丁。D3D 对越界的控制点下标不作规定；NIR 要求数组访问在界内。属性 `TCS_VERTICES_OUT` 决定控制点输出数组的长度。`TES_PRIM_MODE` 按 `MESA_PRIM_LINES`、`MESA_PRIM_TRIANGLES`、`MESA_PRIM_QUADS` 换成三种域，其他值回错。`TES_SPACING` 的取值按 `enum pipe_tess_spacing`（0 奇分数、1 偶分数、2 等值），到 NIR 的 `enum gl_tess_spacing`（1 等值、2 奇分数、3 偶分数）要逐值换，取值范围与 `nir_to_tgsi_info.c` 的三条 `STATIC_ASSERT` 一致，不能按取模互逆；其他值回错。`TES_VERTEX_ORDER_CW` 取反落成 `ccw`，`TES_POINT_MODE` 原样落成 `point_mode`。回错的原因带上取值或语义名。
15. 片元位置的像素中心：`ttn_frag_coord_center` 比较着色器要的像素中心（`TGSI_PROPERTY_FS_COORD_PIXEL_CENTER`，落在 `info.fs.pixel_center_integer`）与驱动原生给的像素中心（`pipe_caps` 的 `fs_coord_pixel_center_integer`、`fs_coord_pixel_center_half_integer`）。着色器要半像素中心而驱动只给整数中心时，位置的 `.xy` 加 0.5；着色器要整数中心而驱动只给半像素中心时减 0.5；驱动原生给着色器要的那一种时不改。位置作为系统值读取（`load_frag_coord`）与作为输入变量读取两条路都经过这一步。
16. 位置的插值位置：D3D10.1 起像素着色器的位置输入可以声明成按采样（`linear noperspective sample`，逐采样执行并读当前采样的位置）或按质心（D3D11 功能规范 25.2、16.9.3.2）。D3D10 前端把插值位置写进 TGSI 声明。位置是输入变量时，`sample`、`centroid` 记在变量上，由驱动按它插值；位置是系统值时（panfrost v6 起 `fs_position_is_sysval`），`ttn_frag_position` 对按采样的位置置 `uses_sample_shading`，`.xy` 取第 15 步的像素中心加 `load_sample_pos` 减 0.5，`.z`、`.w` 取 `load_frag_coord` 原值。这与 Vulkan 在逐采样执行时 FragCoord 含采样位置的做法相同 `[参考: mesa/src/mesa-26.0.8/src/compiler/nir/nir_lower_wpos_center.c:29-34,52-53]`。按质心的系统值位置无参考：系统值没有质心的取法，仍取像素中心。
17. 系统值统一补成四分量：一分量的系统值（顶点号、实例号、图元号、调用号、采样号、覆盖输入等）复制到四个分量，二、三分量的补齐最后一个分量。D3D10 前端保留操作数原有的 swizzle，打包在寄存器非 x 分量上的系统值（例如 `v0.y` 的 `SV_VertexID`）读的是 `.yyyy`；不补齐时 ALU 源分量越界。

### 约束

- 名字表与枚举要按 `TGSI_PROPERTY_COUNT` 对齐。`tgsi_strings_check` 在调试构建里核对表长，不对齐会在启动时断言。
- `ureg_set_any_inout_decl_range` 允许声明任意的输入输出范围。外壳与域着色器的补丁输出按通道数组声明，不止 0 到声明的个数。只加实现会因缺少原型被 `-Werror=missing-prototypes` 拦下，因此同时加原型。
- 输入间接寻址与非常规声明返回错误，不中止进程。
- `VARYING_SLOT_PATCH0` 与 `VARYING_SLOT_MAX` 同值，`VARYING_SLOT_MAX` 又是"不认识的语义"的哨兵。补丁语义要按语义名放行，不能只看位置，否则补丁槽 0 会被当成不认识。
- 细分的划分号不能按 `(value + 2) % 3` 换算：`pipe_tess_spacing` 的 1 是偶分数，取模后得到 0（`TESS_SPACING_UNSPECIFIED`），不是 `TESS_SPACING_FRACTIONAL_EVEN`。三个值逐一列出来换。
- 细分因子带下标的写只能写一个分量：元素号由下标给出，多分量写没有落点，回错并写输出号与写掩码。不带下标的写按写掩码逐分量写，掩码越过因子数组的长度（外 4、内 2）时回错。D3D 的翻译器把每个因子写成单分量。
- 非常量因子不能被折叠，上限与取 2 的幂要留在 NIR 里；常量因子由 `nir_opt_constant_folding` 折成常量。
- 外壳控制点阶段与补丁阶段之间的屏障要覆盖 `nir_var_shader_out`，否则补丁阶段可能看不到别的调用写的补丁数据。
- 外壳按控制点读输出的两个回错：输出变量上没有控制点下标时 `tessellation output N read without a control point index`，输出寄存器带相对下标时 `relative output register read (output N)`。两条都不落到断言上：不认识的形状要能整条着色器作废并写出原因。
- D3D 的 `SV_Position.xy` 是像素中心：像素 (x, y) 读到 (x + 0.5, y + 0.5)。D3D10 前端因此写半像素中心；TGSI 属性不写时取值同样是半像素中心。
- panfrost 在 v6 及以后只原生给整数中心（`pan_screen.c` 的 `fs_coord_pixel_center_integer = arch >= 6`）。后端的 `nir_lower_frag_coord_to_pixel_coord` 把 `load_frag_coord` 换成整数像素坐标，并约定像素中心的差值已由前端补上 `[参考: mesa/src/mesa-26.0.8/src/compiler/nir/nir_lower_frag_coord_to_pixel_coord.c:16]`。GL 的状态跟踪器用 `nir_lower_wpos_ytransform` 补这个差值 `[参考: mesa/src/mesa-26.0.8/src/compiler/nir/nir_lower_wpos_ytransform.c:181]`；TGSI 进来的着色器不经过状态跟踪器，由第 15 步补。
- 当 `.xy` 少 0.5 时，Mali-G610 上按位置算出的值都差半个像素。开发板实测：探针 `sm5_call` 在像素 (0,0) 的第 0 通道（`SV_Position.x * 2`）得 0，WARP 得 1；探针 `sm5_gather` 的坐标 `SV_Position.xy / 64` 落在纹素角上，2x2 收集偏左上一格，像素 (15,29) 的四个比较结果全是 0，WARP 有一个 1。
- 深度（`.z`）与 `.w` 和像素中心无关，不改。没有屏时（`tgsi_to_nir_noscreen`）按驱动两种都给处理，位置不改。
- 不读位置的着色器不受影响；读位置但不用于计算输出的着色器经死代码消除后二进制不变。59 个开发板取的 dwm 着色器里 12 个像素着色器声明了位置输入，`bin_hash` 与改动前逐个相同。

## D11-SM5-T2N-OUT 输出寄存器的写

### 触发条件

`ttn_emit_instruction` 的目的操作数是 `TGSI_FILE_OUTPUT` 时进入 `ttn_store_output_dst`。

### 流程

1. 外壳之外的阶段：输出先写进每个输出一份的函数寄存器（有子程序时是着色器级变量），收尾由 `ttn_add_output_stores` 存进输出变量。顶点与域着色器在每条 `RET` 前也补存一次，`ttn_finalize_nir` 再把两者的输出改成临时变量（`nir_lower_io_vars_to_temporaries`），出口只存一次。几何着色器在每次 `EMIT` 前存。
2. 外壳：每次写都直接落成输出变量上的 `store_deref`，与 GLSL 到 NIR 的 TCS 做法相同，外壳没有输出寄存器，收尾不存。
   - 控制点输出写 `[控制点][寄存器]`。控制点取目的操作数的维度（经 `ttn_vertex_index` 夹取）；没有维度时取 `load_invocation_id`：D3D 的控制点输出不带控制点下标，每个调用写自己那一格。
   - 细分因子写进紧凑的标量数组（`ttn_store_tess_level`）：先按 `dcl_hs_max_tessfactor` 夹上限、按属性取 2 的幂（见 `D11-SM5-T2N-INTRP` 第 9、10 条）；不带下标的写按写掩码逐分量写数组元素；带下标的写（分叉阶段按实例号写因子数组）只写一个分量，元素号是下标加寄存器在声明里的偏移，动态元素号夹到最后一个元素。
   - 补丁常量写进补丁级变量（`ttn_store_patch_output`）。外壳不收输出数组声明，补丁常量各是单独的 vec4 变量；带相对下标的补丁常量写与读回错，原因写输出号。
3. 寄存器相对下标 `OUT[ADDR + n]`：属于带 `ArrayID` 的 TGSI 数组声明的输出在数组内寻址；其余输出各是独立的寄存器或变量，`ttn_store_output_candidates` 在 n 与其后声明的每个输出 k 上做一次条件写（地址等于 k - n 时写第 k 个）。外壳里候选只取控制点输出，控制点仍按第 2 步取。越界的地址不写任何输出。

### 约束

- 外壳的输出要跨调用可见：补丁阶段按控制点读输出、合并阶段读因子，读的都是别的调用写的那一份。收尾才存的写排在这些读之后，读到的是没有写过的内容。因此外壳只有写出处这一条路。
- 外壳不支持 TGSI 的输出数组声明，也不支持标量语义（点大小、层号、视口号、图元号）与紧凑裁剪距离的控制点输出：它们没有每个控制点一份的 NIR 形状。两者回错并写寄存器号与语义。D3D10 前端不发这两种。
- 外壳之外的阶段带 2D 下标的输出写回错。写未声明的输出回错。
- 不带 `ArrayID` 的输出逐个声明，相对下标的写不能落成 `store_reg_indirect`：`nir_lower_reg_intrinsics_to_ssa` 对非数组寄存器不看间接下标，值总落到第 n 个输出，NIR 校验也查不出。

## D11-SM5-T2N-RES 资源查询与相对下标资源

### 触发条件

`SVIEWINFO`（D3D 的 `resinfo`）、`SAMPLE_INFO`、`SAMPLE_POS`，以及采样视图或采样器带相对下标的 `SAMPLE` 一族。

### 流程

1. `ttn_sviewinfo` 发 `txs` 与 `query_levels`。mip 号不小于级数时 `.xyz` 取 0，`.w` 仍是级数（D3D11 功能规范 22.4.14 Restrictions 4；gallivm 对同一条 TGSI 也这样做 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/gallivm/lp_bld_sample_soa.c:4439-4457]`）。mip 号是无符号数，按 `lod >= levels` 比较。
2. `SAMPLE` 一族的相对下标采样视图与采样器落成 `nir_tex_src_texture_offset` 与 `nir_tex_src_sampler_offset`。`SVIEWINFO` 的 `txs`、`query_levels` 与 `SAMPLE_INFO`、`SAMPLE_POS` 的 `texture_samples` 在采样视图带相对下标时同样各带一个 `nir_tex_src_texture_offset`，运行时槽号是基址加相对寄存器的值；目标与返回类型取基址那条声明。
3. 相对下标 `t[r + n]`、`s[r + n]` 从基址 n 起，到能落到的最后一个槽都登记进 `textures_used`、`samplers_used`，`num_textures` 取到末尾。能落到的槽数是 D3D 的槽上限与屏的上限的较小者：t# 128 个 `[SDK: um/d3d11.h:408]`，s# 16 个 `[SDK: um/d3d11.h:418]`；没有屏时只取 D3D 的上限。

### 约束

- TGSI 里没有相对下标资源的声明范围：D3D10 前端只按基址声明一个采样视图。panfrost 按 `BITSET_LAST_BIT(textures_used)` 定纹理个数，描述符表的长度取它与已绑定个数的较大者；只登记基址时动态下标读到表外，而不是 D3D 规定的未绑定资源。
- 驱动要按动态槽号回答尺寸与采样数。panfrost 的做法：带 `texture_offset` 的 `txs`、`query_levels` 与 `texture_samples` 读本阶段全部采样视图逐槽一条的表（系统值 `PAN_SYSVAL_TEXTURE_SIZE_TABLE`、`PAN_SYSVAL_TEXTURE_SAMPLES_TABLE`，`pan_nir_lower_sysvals.c` 与 `pan_cmdstream.c`），槽号不小于已绑定的视图个数时回 0（没有绑定的资源）。没有参考实现：PanVK 与 asahi 从显存里的纹理描述符读尺寸，gallium 的 panfrost 不把描述符表的地址交给着色器，驱动因此另建一张只含查询结果的表。
- 尺寸里的数组层数取视图自己的层范围（`first_layer`..`last_layer`），立方体数组视图按每个立方体 6 个面换算；图像视图（`RESQ`）同样取视图的层范围，立方体资源上的二维数组图像按面数报。

## D11-SM5-T2N-CHK 输入校验与回错

### 触发条件

`ttn_compile_init` 在 `tgsi_scan_shader` 之后、解析之前调用 `ttn_validate_tgsi`；所有回错经 `ttn_fail` 与 `ttn_failf`。

### 流程

1. 逐条指令校验每个源、目的、地址寄存器与纹素偏移：
   - 输入（不带相对下标时）、输出、临时、立即数、系统值、采样视图的号不超过声明的最大号；
   - 地址寄存器只有 0 号；采样器、图像、缓冲、采样视图、常量缓冲不超过 gallium 的槽上限；
   - 临时、地址、立即数、系统值不带 2D 下标。
2. `SAMPLE` 一族与 `SVIEWINFO` 的源 1 必须是采样视图，带采样器的源 2 必须是采样器。旧式取数指令（`TEX` 一族、`TXD`、`TG4`、`LODQ`）与 `TXQ` 的采样器操作数必须是采样器：`TEX2`、`TXB2`、`TXL2`、`TG4` 在源 2，`TXD` 在源 3，其余在源 1。这些指令以采样器号同时作采样视图号，按号取 `PIPE_MAX_SAMPLERS` 长的采样器表。
3. 内存操作码的资源（`STORE` 在目的 0，其余在源 0）必须是缓冲、共享内存或图像，不带相对下标；`RESQ` 只收图像。
4. 声明一侧：语义号越过 GENERIC 与 PATCH 的 32 个槽、TEXCOORD 的 8 个槽，插值方式不在 `TGSI_INTERPOLATE_*` 之内，采样视图四个分量的返回类型不同，或声明的文件不是输入、输出与常量时回错。顶点着色器的输入不按语义落槽，不查语义号；输入号不小于 `PIPE_MAX_ATTRIBS`（32）与屏报的顶点阶段 `max_inputs` 的较小者时回错。D3D11 的顶点着色器有 32 个输入寄存器（`D3D11_VS_INPUT_REGISTER_COUNT`）`[SDK: um/d3d11.h:1033]`。`location` 取 `VERT_ATTRIB_GENERIC0` 加寄存器号，与 `spirv_to_nir` 对 Vulkan 顶点输入的取法相同：16 号起越过 GL 的 `VERT_ATTRIB_GENERIC15`，`inputs_read` 是 64 位，放得下；`driver_location` 是寄存器号，panfrost 按它取属性。
5. 回错原因写指令号、操作码名、操作数（文件名与寄存器号）、语义名与下标、属性名与取值。
6. 失败原因按线程保存：`tgsi_to_nir_last_error` 返回本线程最近一次调用的原因，那一次成功时返回 NULL；`tgsi_to_nir` 与 `tgsi_to_nir_noscreen` 入口先清空。`tgsi_to_nir_reason` 另把原因写进调用方给的缓冲区。

### 约束

- `tgsi_scan_shader` 的 `file_max` 只来自声明，不看指令的操作数；翻译函数按寄存器号直接取按声明分配的表。没有第 1 步时，越过声明的号在发布构建越界读写，在调试构建断言中止宿主进程。
- 第 1 至 4 步之后，`ttn_sample`、`ttn_sviewinfo`、`ttn_tex`、`ttn_txq`、`ttn_mem` 里的断言与 `UNREACHABLE` 只防翻译器自身的错误。
- 旧式取数指令与 `TXQ` 的采样器带相对下标时，由 `ttn_tex`、`ttn_txq` 回错，原因写操作码与 `SAMP[n]`：这两个函数只按基址取采样器。
- 语义号越过槽数的声明回错。GENERIC 32 的槽号与哨兵 `VARYING_SLOT_MAX` 同值，原来就按不认识的语义回错；更大的号原来落到哨兵之后，`outputs_written` 等 64 位位图的移位越界。D3D9 前端把部分用法号换算成 GENERIC 的号（例如 `10 * index + 22`），用法号大时会超过 31。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 保留本项目的 `ttn_barrier`，只补共享内存的范围 | 当整段替换成 vw 的写法时，TCS 输出会被牵进未翻译的阶段。因此保留本项目函数，只补共享内存一项。 | 整段替换 | `ttn_barrier` |
| 共享内存声明不建变量，`shared_size` 按上限写 | 当声明不建变量时，`dcl_mem` 会落到只认输入、输出与常量的断言；TGSI 的声明没有长度字段，本模块不知道声明总长。因此只记上限 32768；按上限写挡不住越界，越界的约束归知道总长的前端。 | 给共享内存建变量；按声明长度写 `shared_size` | `ttn_emit_declaration` |
| 缓冲内存的其余操作返回错误 | 当坏输入进入缓冲分支的默认情形时，`UNREACHABLE` 会中止进程，而驱动运行在 dwm 里。因此改用 `ttn_fail` 返回错误。 | 保留 `UNREACHABLE` | `ttn_mem` |
| 着色器缓冲上的原子由本项目新写 | 当追加与消耗计数器落在 `TGSI_FILE_BUFFER` 上时，vw 只在图像与共享内存上做原子。因此补 `ssbo_atomic` 与 `ssbo_atomic_swap`。 | 计数器改用计数器图像 | `ttn_mem`、`uav_counter_atomic` |
| 不合 vw 的采样分支 | 当替换成 vw 的 `ttn_tex` 时，纹理与采样器会并成一个变量，本项目分开绑定的做法失效。因此保留 `ttn_sample` 一族。 | 用 vw 的采样分支 | `ttn_sample`、`get_sview_var` |
| 不合 vw 的 switch | 当替换成 vw 的原生 switch 时，SM4 的 NIR 形状会变，dwm 着色器的 `bin_hash` 不再相同。因此保留本项目的做法。 | 用 vw 的 switch | `ttn_scan_switch`、`ttn_cont_flag` |
| 不合 vw 的地址寄存器与循环方案 | 这两项属上游 26.1 的变化，SM4 依赖现在的形状。因此不合。 | 每个地址寄存器一个 `nir_def`；改用 `nir_lower_continue_constructs` | `ttn_src_for_file_and_index` |
| 合入 vw 的细分因子与补丁变量，不合裁剪距离 | 当外壳与域的翻译要经 `tgsi_to_nir` 时，因子与补丁变量必须在这里落地；裁剪距离仍属控制点输出的一部分，等整链验证再做。因此只合补丁变量与因子。 | 只合因子属性、不建补丁变量；整段合入含裁剪距离的 TCS、TES 支持 | `ttn_emit_instruction`、`ttn_emit_declaration` |
| 外壳的每次输出写都直接落成输出变量上的 `store_deref`，收尾不再存 | 当先写函数寄存器、收尾再存时，每个控制点改自己的一份，补丁阶段看不到别的调用写的因子与控制点输出；写出处直接写、寄存器维度下标、收尾按调用号存三条路并存时，修一处另两处失配，寄存器相对下标还被当成控制点下标。GLSL 到 NIR 的 TCS 只有写出处这一条路。因此外壳不建输出寄存器，只留这一条。 | 照 SM4 的收尾统一存输出；保留三条路逐条修 | `ttn_store_output_dst` |
| 不在 TGSI 数组里的输出，相对下标写在候选输出上逐个条件写 | 当 `OUT[ADDR + n]` 落成单个寄存器上的 `store_reg_indirect` 时，`nir_lower_reg_intrinsics_to_ssa` 把它当普通写，值总落到第 n 个输出，校验也查不出；TGSI 里没有前端可用的输出范围声明。读输入的相对下标已经按声明过的输入逐个选（`ttn_input_indirect`）。因此写按同一办法逐个条件写，各阶段共用。 | 前端按 `dcl_indexrange` 声明 TGSI 输出数组；回错 | `ttn_store_output_candidates` |
| 控制点下标夹到界内，外壳与域的输入另夹到补丁的控制点个数 | 当动态下标不夹取时，poly 按下标换算的地址落到别的补丁或缓冲之外。几何着色器的输入已经按"NIR 的数组访问须在界内"夹到最后一个顶点。因此三处共用一个函数。 | 各处分别写 | `ttn_vertex_index`；`ttn_gs_input` |
| 解析之前按扫描结果统一校验操作数 | 当寄存器号越过声明、资源文件与操作码不配时，翻译函数按号直接取表，发布构建越界读写，调试构建断言中止 dwm。逐处把断言改回错容易漏。因此在一处查完，校验之后的断言只防翻译器自身的错误。 | 逐处把断言改成回错 | `ttn_validate_tgsi` |
| 失败原因按线程保存，入口清空，另给带输出参数的入口 | 当原因放在全局变量里、成功时不清空时，前端在别的原因失败时取到的是上一个着色器的原因，多线程建着色器时原因会串。 | 只在入口清空 | `tgsi_to_nir_last_error`、`tgsi_to_nir_reason` |
| 保留 `TCS_TESS_FACTOR_ROUND_TO_POW2` 的取整落法，D3D10 前端不发该属性 | 当外壳按 2 的幂取整时，产出的图元多于参照设备（开发板实测 `tess_domain_so tri/pow2/fac-distinct` 246 条对 WARP 135 条）；D3D11 细分器把 2 的幂划分当作整数划分。因此 D3D10 前端不发属性，`tgsi_to_nir` 的取整落法保留给其它 TGSI 来源。 | 外壳把因子取到 2 的幂、域按等值间隔 | `TGSI_PROPERTY_TCS_TESS_FACTOR_ROUND_TO_POW2`；微软参考细分器 `tessellator.cpp` 的 `TessellateTriDomain` |
| 因子夹取保留 NaN | 当夹取用 `fmin(NaN, 上限)` 时，Mali 得上限，本该被裁的补丁出了几何。因此 NaN 原样落地，由细分器裁掉。 | 直接 `fmin` | `ttn_emit_instruction` 的细分因子分支；探针 `tess_cull` |
| 上限属性按位形还原成浮点，越界按 64 | 当把属性当整数用时，`dcl_hs_max_tessfactor` 的浮点位形会被读成一个巨大的整数。因此用 `memcpy` 还原并校验范围。 | 按整数处理 | `TGSI_PROPERTY_TCS_TESS_FACTOR_MAX` |
| 补丁语义按语义名放行 | 当只按位置判 `VARYING_SLOT_MAX` 时，补丁槽 0 与哨兵同值，合法的补丁常量会被判成不支持。因此补丁语义不看位置哨兵。 | 放宽哨兵比较 | `tgsi_varying_semantic_to_slot` |
| 片元位置的像素中心差值在 `tgsi_to_nir` 里按驱动 caps 补 | 当驱动只原生给整数中心而着色器要半像素中心时，panfrost 的后端不补差值，`SV_Position.xy` 少 0.5。`tgsi_to_nir` 是 TGSI 着色器进 NIR 的唯一入口，读得到屏的 caps。因此在这里比较两边、补差值，D3D9 前端自己补过时（声明整数中心）不再补。 | 在 D3D10 前端发 `ADD 0.5`（前端拿不到屏的 caps，软件屏原生给半像素中心时会多补）；改 panfrost 的 `nir_lower_frag_coord_to_pixel_coord`（GL 的状态跟踪器已经补过，再补会加两次） | `ttn_frag_coord_center`；探针 `sm5_call`、`sm5_gather` |
