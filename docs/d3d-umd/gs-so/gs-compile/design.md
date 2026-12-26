# 几何着色器编译与直接绘制的设计

本文件写几何着色器拆分、编译与派发的工作原理、数据结构与设计选择。绘制形态的支持与跳过一览见 [README.md](README.md)。

## 概述

一份几何着色器编译后不产生单一程序，而是四段：顶点着色器的软件变体、主 GS、count、pre-GS 与 rast。软件变体把每个顶点的输出写进一块全局的顶点输出缓冲；主 GS 按输入图元决定输出拓扑。pre-GS 计算出这次绘制能写多少个整图元并推进偏移。rast 按输出顶点重新运行一遍几何着色器，选出该顶点的输出后交给光栅化。三级计算作业的参数放在 GPU 内存的三个参数缓冲里，程序按系统值取地址。各段共用一份每批 heap 和一批参数缓冲；索引由各段按索引缓冲的 GPU 地址取。

## D3D-GSSO-GS-LOWR 建时 NIR 降级

### 触发条件

当 panfrost 收到一份几何着色器时，先对它做与顶点着色器相同的建时降级，再交给 `src/poly` 拆分。

### 流程

1. `panfrost_gs_prepare_nir` 收下字节码翻译出的 NIR。
2. `panfrost_gs_lower_poly_intrinsics` 把 poly 的内部指令改写成驱动接受的形式。两个参数缓冲改按系统值取地址。
3. `lower_ro_to_rw` 把 poly 的"只读地址"改指向驱动自己的越界地址。程序照读读到 0，写入被硬件丢弃。
4. `pan_nir_guard_poly_threads` 在程序开头判线程号是否越过网格（网格从 GPU 内存里的参数缓冲读，可以由 setup 内核在 GPU 上写）。派发按整个工作组，多出来的线程在程序里返回。
5. `pan_nir_lower_poly_to_compute` 把主 GS 与 count 改成计算程序，工作组大小 64。
6. `pan_nir_fixup_rast_outputs` 补全 rast 的输出描述。拆分留下的 `store_output` 只含位置，缺基址、分量类型与槽数。标量整型输出只保留第一个分量。
7. `pan_nir_guard_rast_writes` 把 rast 里不写 shader output 的内存写（流输出的全局写、几何着色器自己的存储、图像写与结果没人用的原子）限定在 IDVS 的位置段，不论带不带流输出。
第 4～7 步在 `src/panfrost/compiler/pan_nir_poly.c`，与 PanVK 共用一份；四段的拆分、残留检查、编译与空二进制判定在 `pan_gs.c` 的 `pan_gs_build_programs`，应用的几何着色器与内部直通几何着色器都走它。
8. `panfrost_gs_lower_nir` 完成各段的降级，把参数缓冲地址交给系统值。

### 无法识别的内部指令

当 NIR 里还留下驱动无法识别的内部指令时，编译无法继续。这类指令包括 `*_poly`、`emit_vertex`、`load_per_vertex_input`。`panfrost_gs_unsupported_intrinsic` 在进编译器之前判掉，创建几何着色器返回失败。这些指令进了 bifrost 会触发断言，板上表现为驱动进程停止响应。

## D3D-GSSO-GS-SPLIT 拆分与形状判定

### 触发条件

当驱动收到一份几何着色器的 NIR 时，调用 `poly_nir_lower_gs` 拆分。Mali-G610 的硬件只在顶点着色器里按顶点执行程序，没有图元级的可编程阶段，几何着色器只能由软件补齐。

### 拆分结果

- 主 GS 是计算程序，每个输入图元一个线程，把输出写进索引缓冲，或者只记数量。
- rast 是硬件顶点着色器，每个输出顶点执行一遍几何着色器，选出该顶点的输出，再交给光栅化。
- count 与 pre-GS 处理输出数量要到运行时才知道的情形。count 数出每个输入图元发出几个图元；前缀和计算出每个图元的起始位置；pre-GS 按总数截断。前缀和与 count 的接线见[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）。
- 输入装配按拓扑类取顶点：列表拓扑用"图元号乘每图元顶点数加顶点号"，条带用顶点号窗口。邻接拓扑的窗口见[邻接图元](../adjacency/README.md)。

### 形状判定

拆分时先看输出拓扑能否在编译时定下来（`is_strip_topology` 与 `poly_nir_lower_gs` 的形状选择）：

| 条件 | 形状 | 主 GS | rast 的索引 |
|---|---|---|---|
| 所有 `emit_primitive` 都在起始块里、参数是常数，索引恰好是列表拓扑 | `STATIC_PER_INSTANCE` | 不派发 | 无索引 |
| 同上，索引是 `0,1,2,3…` 的条带 | `STATIC_PER_PRIM` | 不派发 | 无索引 |
| 同上，索引能写进 64 项的静态表 | `STATIC_INDEXED` | 不派发 | 8 位静态索引 |
| 其余情形，数量或拓扑要到运行时才知道 | `DYNAMIC_INDEXED` | 派发，写索引缓冲 | 32 位索引 |

- 只有输出数量有静态值时才尝试静态拓扑。数量无法计算时形状是动态。
- 主 GS 编译结果是空二进制、形状又不是动态时，不保留主 GS。绘制时按"没有主 GS"处理。

## D3D-GSSO-GS-CSO 四段程序与 CSO

### 流程

1. `panfrost_create_gs_state` 调用拆分，取得四段 NIR。
2. `panfrost_compile_one_variant` 把主 GS、count、pre-GS 编成计算程序（只编一个变体的 CSO，外壳与域的变体同用）；`pan_gs_compile_rast` 把 rast 编成硬件顶点着色器。
3. `pan_gs_compiled_ok` 逐段检查编译结果。某一段编出空二进制、或动态拓扑缺主 GS 时，创建失败并输出原因。
4. 四段程序各挂在一个 CSO 上，由 `panfrost_bind_gs_state` 绑定、`panfrost_delete_gs_state` 释放。
5. `panfrost_gs_context_init` 在 `RK_GS` 打开时注册创建、绑定、删除三个钩子。`RK_GS=0` 时不注册，绘制路径与没有几何着色器时相同。

### 变体

- 主 GS 与 count 只有一个变体，不随片元着色器变化。
- rast 与普通顶点着色器一样，按片元着色器的插值取变体，由 `pan_gs_rast_variant` 选取。

### 几何槽里是域着色器字节码建的流输出对象

D3D 允许用域着色器字节码建只做流输出的对象（见[流输出](../stream-output/design.md)的 `D3D-GSSO-SO-DECL`）。这一种的写入口是内部直通几何着色器：把域写出的那组输出原样写进几何着色器的输出，截断与偏移仍然由几何链的 pre-GS 推进。

| 项 | 做法 |
|---|---|
| 建对象 | 只转流输出声明（`pan_gs.h` 的 `panfrost_xfb_from_decl`），留下域的 NIR，四段程序不编——程序的输入图元（＝细分输出的图元）要到补丁绘制时才知道。域的全部输出（含 `SV_PrimitiveID` 与两个整层选择）都由直通程序逐顶点搬。另有一条「声明一条不剩」的防御分支：前端先把 `RegisterIndex` 为 `0xffffffff` 的空洞条目摘掉（`Shader.cpp` 的 `NumEntries - num_holes`），而带流输出的程序必须 `output_count > 0`（`nir_validate.c` 的断言），这一形态不会出现 |
| 编程序 | 每种细分输出图元第一次补丁绘制时 `panfrost_gs_tess_passthrough` 编一份：共用生成器 `pan_nir_passthrough_gs` 生成直通程序，经 `pan_gs_create_state` 走与上面同一套 |
| 缓存 | 一份程序只对应一种输入图元，挂在流输出对象 CSO 上按图元索引的数组里（`pan_gs_passthrough_cache`），随对象释放 |
| 换进几何槽 | 这一笔里取出的那一份换进几何槽，结束时恢复成流输出对象；计划与派发链与应用写的几何着色器完全相同 |
| 只对补丁拓扑 | 非补丁拓扑的绘制整次跳过并写原因（`PAN_GS_SKIP_TESS_SO_DRAW`）：没有细分器写下的域点，直通程序一个顶点也取不到 |
| 单测 | `pan_gs_tess_so_test.c`：槽的取值逐值、`SV_PrimitiveID` 仍被拒、两个整层选择补搬（输出掩码、`nir_lower_io` 后的写次数、rast 段的写）、三种图元各走一遍生成与改写（输入输出图元、顶点数、`poly_gs_info` 的图元与流输出开关、rast 段的全局写条数）。编译与接线要上下文，不在单测里执行 |

## D3D-GSSO-GS-VSSW 顶点着色器软件变体

### 触发条件

当绘制绑定几何着色器时，几何着色器的输入由软件装配。驱动为前置的顶点着色器另编一份软件变体，与硬件变体、流输出变体并存。`panfrost_gs_compile_vs_sw` 在几何着色器创建时编它。

### 流程

1. `lower_vs_before_gs` 把顶点着色器的输出改写成全局写，写进本次绘制的顶点输出缓冲。
2. `panfrost_gs_vs_sw_nir` 生成软件变体的 NIR。
3. `lower_vs_sw_input` 改写取输入的部分：软件变体由计算作业执行，取属性要显式给出顶点号与元素号。
4. 派发时网格是（顶点数，实例数），工作组 1×1×1。
5. 软件变体编不出时，这次绘制整次跳过。

### 空输出

当绑定的顶点着色器一个输出也不写时，软件变体的编译结果是空二进制，驱动不派发它。设备初始化时创建的空顶点着色器属于这种情形。此时几何着色器读到的是安全页上的 0，输出都落在原点。日志行 `empty (VS has no outputs)` 与真的编译失败 `NOT compiled` 分两种写法。

### 下一阶段是外壳

同一个顶点着色器也可能把控制点交给外壳（曲面细分），那一份采用同一条软件顶点路径：输出写顶点输出缓冲，外壳的计算程序按控制点读。编译入口 `panfrost_gs_compile_vs_sw` 收一个表示下一阶段的参数，按它选键：下一阶段是几何着色器用 `panfrost_vs_key::sw_before_gs`，是外壳用 `sw_before_tcs`。两个键在编译时只影响两处——按非 IDVS 编（`panfrost_shader_compile` 的 `inputs.no_idvs`），以及磁盘缓存的键（两种用途的产物分开存取）；产出的 NIR 形态相同（`lower_vs_before_gs` 的输出行号在阶段不是顶点时取全局调用号，阶段由调用时机决定）。

一个 CSO 只有一个软件变体的槽（`panfrost_uncompiled_shader::vs_sw`）：同一种键已经编过就复用，键换了先释放旧产物再编，同一个顶点着色器既接几何着色器又接外壳时两种各编一次。下一阶段除这两个之外一律不编并写原因（日志写明收到的阶段）。建 CSO 时还不知道下一阶段，先按几何着色器编一份；接外壳的那一份由细分派发链在绘制时另编。

## D3D-GSSO-GS-PASS 内部直通几何着色器

### 触发条件

v10 的硬件顶点着色会为无效索引投机执行。顶点着色器写存储缓冲、做原子或写存储图像时，多执行的调用会把写多算：写多、计数偏大、图像落在错误的像素。应用没有绑几何着色器、顶点着色器又写外部内存时，驱动给这次绘制绑一份自己生成的直通几何着色器，顶点阶段改由几何链第一步的软件顶点着色器执行。

### 选路

`pan_sidefx.h` 的 `pan_sidefx_route` 是纯函数，`panfrost_draw_vbo` 每次绘制调一次；主机单测 `pan_sidefx_test.c` 与驱动用同一份判断。三个输入是应用绑了几何着色器、顶点着色器有没有写外部内存的指令、几何着色器模拟是否开着。

| 应用绑了几何着色器 | 顶点着色器写外部内存 | 模拟开着 | 走哪条路 |
|---|---|---|---|
| 否 | 否 | 任意 | 硬件顶点阶段，与没有这套机制时相同 |
| 否 | 是 | 否 | 硬件顶点阶段。没有几何链可以走 |
| 否 | 是 | 是 | 绑直通几何着色器，走几何链 |
| 是 | 任意 | 任意 | 硬件顶点阶段。应用那条几何链的第一步本来就是软件顶点着色器 |

"写外部内存"取 `panfrost_uncompiled_shader::writes_external_memory`：建 CSO 时按 `nir_intrinsic_writes_external_memory` 逐条指令扫描。流输出的写由驱动自己加，不算在内。带流输出但不写内存的顶点着色器因此不经过这条路。

### 生成与缓存

- 生成器是 `src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_passthrough_gs`，与 PanVK 共用，移植自 Asahi 的 `hk_nir_passthrough_gs`。输入取源阶段软件变体写进顶点输出缓冲的那组输出（`vs_sw_outputs`，顶点输出缓冲的行按它紧凑排），每个输出顶点把一个输入顶点的各个输出逐分量移到同名输出。输入图元取绘制拓扑分解后的图元；点送出点，线与三角形送出条带；邻接图元只送出图元本身的顶点。
- 源阶段不写位置（只写 UAV 或只做流输出）时，每个输出顶点写一个 NaN 位置：不补时 tiler 读未写的位置，PanVK 在开发板上实测到 `DATA_INVALID_FAULT`。NaN 位置被光栅化器丢弃。
- 顶点着色器同时声明流输出时，声明照 Asahi 的 `xfb_passthrough` 交给直通几何着色器：生成器把顶点着色器的 `xfb_info` 复制到新着色器上，poly 据此在 rast 程序里写流输出、在 pre-GS 里推进偏移。这一条路不经过 `panfrost_launch_xfb`（那条路只给硬件顶点着色器的 XFB 程序用），流输出只算一遍。
- 直通几何着色器与应用的几何着色器走同一套拆分与编译（`pan_gs_create_state`），`panfrost_gs_programs::passthrough` 记下来源。
- 缓存是来源 CSO（顶点着色器、域着色器或域字节码建的流输出对象）上按图元索引的数组（`pan_gs.c` 的 `pan_gs_passthrough_cache`，经 `panfrost_uncompiled_shader::passthrough_gs` 取，读写持来源 CSO 的锁）：第一次用到时建，之后直接取；来源 CSO 删除时随之释放，几何着色器的四段程序一并删掉。建失败的那一种图元不再重试。没有全局表。

### 编译要求的着色器信息

`panfrost_shader_compile` 要求 `shader_info.first_ubo_is_default_ubo` 为真。这一位表示 0 号统一缓冲是默认的 uniform 块，块可以是空的。编译只把这一块和系统值统一缓冲放进可推送的范围。这一位为假时，编译在进后端之前断言失败，进程退出。

几何链里各程序这一位的来源不同。

| 程序 | 这一位怎么来 |
|---|---|
| 顶点着色器，以及它的软件变体 | `tgsi_to_nir` 末尾调用 `nir_lower_uniforms_to_ubo`，不论有没有 uniform 都置真。软件变体是这份 NIR 的克隆，原样带上 |
| 应用的几何着色器，以及拆出的主 GS、count、rast | 同一处翻译置真。主 GS 只改阶段，不改这一位。count 与 rast 从这份几何着色器克隆，带着这一位 |
| pre-GS | `nir_builder_init_simple_shader` 新建，不经过上面的翻译。`panfrost_gs_lower_nir` 在编译前把这一位置真。它不读统一缓冲 |
| 直通几何着色器（写外部内存的顶点或域着色器、邻接拓扑的那一份，以及用域着色器字节码建的流输出对象在补丁绘制时编的那一份） | `panfrost_gs_passthrough_nir` 同样用 `nir_builder_init_simple_shader` 新建，不置这一位。主 GS、count、rast 从它克隆，三份都是假。pre-GS 仍由上面那一行置真，但主 GS 先编译，断言发生在主 GS |

因此 `panfrost_gs_lower_nir` 在拆分之前把直通几何着色器的这一位置真。三份克隆与应用的几何着色器同一来路。直通几何着色器不读默认统一缓冲，0 号块是空的。

### 绘制

1. 绑直通几何着色器（`bind_gs_state`），调 `panfrost_gs_draw_vbo`，再解绑。
2. 绑定与解绑都会置几何阶段的着色器脏位。解绑后恢复成绑之前的取值，之后的普通绘制不因为这一次绑定多发几何阶段的命令。
3. 顶点着色器的写由软件变体执行：网格（顶点数，实例数），带索引时 GPU 取索引、一个索引一次。不认图元重启时几何链按原拓扑取行，n 个索引派发 n 次；认重启时（D3D 的带索引绘制恒认）在 GPU 上展开成列表，软件变体按展开出的每个位置执行一次（D3D11 功能规范 9.2 节只要求每个产生的顶点在缓存未命中时调用一次）。rast 重新执行的是直通几何着色器本身，它没有内存写。
4. 管线统计按带几何着色器的绘制记，C 由 pre-GS 的 GPU 计数给。

### 走不了几何链的形态

下列形态丢弃这笔绘制并限次写原因。不改回硬件顶点着色器：改回去副作用就多算。

| 原因串（原文） | 条件 |
|---|---|
| `the draw topology cannot be passed through by the internal passthrough geometry shader` | 分解后的图元不是点、线、三角形或两种邻接图元（补丁等） |
| `an indexed strip with primitive restart cannot keep one vertex shader run per index` | 带索引的条带或扇形含图元重启的切段值。段间不能连出图元，单个原拓扑的表表达不了 |
| `the internal passthrough geometry shader was not created` | 直通几何着色器创建失败，原因在创建那一行 |
| `the vertex shader has no output to pass through` | 顶点着色器一个输出变量也没有，没有可以直通送出的输出 |

其余判定与带几何着色器的绘制同一套（`panfrost_gs_draw_supported`）：间接绘制、带索引但拓扑拆不开、索引缓冲读不了、绘制超出每批 heap、分配失败等，原因串见 [README.md](README.md) 的形态表。

## D3D-GSSO-GS-CHK 支持判定与跳过

### 触发条件

每次带几何着色器的绘制在派发之前调用 `panfrost_gs_draw_supported`。

### 流程

1. 判定次序：间接绘制、几何槽里是不是域着色器字节码建的流输出对象（只在补丁拓扑下成立）、绘制拓扑与输入图元是否同类、顶点与片元着色器是否存在、数量与缓冲是否放得下。
2. 输入装配（`pan_sidefx.h` 的 `pan_gs_input_assembly`）不拒任何拓扑：不认重启时取原拓扑，认重启时取分解后的列表拓扑。
3. `pan_gs_so_used` 从流输出声明取出用到的缓冲槽（pipe 的声明与 NIR 的 `xfb_info` 取并集，直通几何着色器的声明在后者），与绑着目标的槽求交得 `so_bound`；没绑目标的槽按已满的缓冲处理，不跳过。
4. 不满足时 `pan_gs_skip` 输出一行日志并返回，这次绘制什么都不派发。
5. 每个原因前 4 次各输出一条，之后每 1024 次一条。按原因分别限次，是为了既看到第一次，又不让日志刷屏。

判定里保留了两个防御分支：间接绘制和拓扑不一致。D3D 运行时会拦下拓扑不一致的绘制，D3D 用户态驱动只有直接绘制入口，这两种情况在现有入口下发不出。

补丁拓扑的绘制不经过这个入口：它由细分链接管，同样的三件事各判一次。目标槽这一条在细分链另有一处 `panfrost_gs_tess_so_targets_ok`（`pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo`，进两遍之前），判据与上面同一条：声明用到的槽要有绑着的目标。细分链原先只按 `ctx->streamout.num_targets` 整笔拒，而声明了流输出、一个目标都没绑时那个数是 0，判不出来，`panfrost_gs_plan_upload` 会按 `so_used` 逐个取 `pan_so_target(ctx->streamout.targets[b])` 解引用空指针。

## D3D-GSSO-GS-PLAN 数量与缓冲计算

### 流程

1. `panfrost_gs_plan_init` 按形状计算出图元数、顶点数、各级网格与索引格式。
2. 同一函数计算出这次绘制需要的顶点输出缓冲、索引缓冲与 count 缓冲的字节数。
3. `panfrost_gs_heap_fits` 判断当前批次的 heap 是否放得下。
4. 放不下时换新批次重来；单次绘制需要的字节超过整个 heap 时整次跳过。
5. `pan_gs_heap_alloc` 在 heap 上按顺序切出各块缓冲，返回 GPU 地址。

### 每批 heap 与栈

| 项 | 大小与规则 |
|---|---|
| 每批 heap | 64 MiB，只供 GPU 使用；放顶点输出缓冲、索引缓冲、count 缓冲与原子返回值转交区。带图元重启的绘制在上面切一段、建这一段的 `poly_heap` 描述符，四块缓冲（含展开后的索引）由 GPU 内核在段内分配；转交区另切一块，不计进这段描述符 |
| 原子返回值转交区 | `input_primitives × atomic_result_words × 4` 字节，按 16 字节对齐计入换批判断；只在结果被用到的原子存在时分配 |
| 线程本地存储 | 取各段程序（含软件变体与 count）里最大的一个 |
| 数量上限 | 转交区超过 32 位，或单次绘制各块（含对齐后的转交区）超过每批 heap、数量超过 32 位时整次跳过 |

heap 里的缓冲跨绘制复用，随批次释放。

### 输入是细分输出（`panfrost_gs_plan_init_tess`）

细分后面接几何着色器时，几何链的输入不是应用给的绘制，而是细分链的输出。计划照同一套算，只有输入这一段换来源：

| 字段 | 来源 |
|---|---|
| 图元数与顶点数 | 细分器写进 heap 的索引数（驱动先执行一遍算数，交批等完成后读回）÷ 每图元顶点数（点 1、线 2、三角形 3），余数丢掉 |
| 输入图元 | 细分输出的图元（点 / 线 / 三角形），不取绘制的拓扑（那是补丁列表） |
| 顶点输出掩码 | 域软件变体记下的那一份（`vs_sw_outputs`），与前置顶点软件变体的掩码不能混用 |
| 索引 | 不填：索引在 heap 里只有 GPU 地址，域软件变体按全局调用号取域点 |
| 实例数 | 取 1。细分器把每个实例的每个补丁都写进同一份索引缓冲，索引数已含全部实例 |
| 起始偏移 | 0：索引在 heap 里从 0 起，属性一个也不读 |

计划的形状、各级程序与 rast 计数与普通输入共用一份代码。几何链的第一段程序由调用方换成域的软件变体（计划入口取的是前置顶点着色器的软件变体）。细分一侧的三遍、代价与两种不选的做法见[与几何着色器、流输出的组合](../../../d3d11/tessellation/tess-gs-so/design.md)。

## D3D-GSSO-GS-PARM 参数缓冲上传

计算程序读不到驱动内部的状态。三个参数缓冲放 GPU 内存，程序按系统值取地址。

| 缓冲 | 内容 |
|---|---|
| 顶点参数 | 输出表、网格、顶点输出缓冲地址、索引缓冲地址、索引宽度与可用项数 |
| 几何参数 | 输入拓扑、网格、count 缓冲与步长、各计数器地址、流输出缓冲基址与大小、偏移槽、索引缓冲 |
| 绘制参数 | 光栅化数量与实例数，排布与间接绘制命令相同 |

### 流程

1. `panfrost_gs_plan_upload` 填三个参数缓冲，把地址交给系统值。
2. 不用的指针一律指向本批次一块清零的安全页。程序照读读到 0，读不到别处。
3. 统计计数器地址由 `pan_gs_ensure_stats` 分配；流输出计数由 `pan_gs_ensure_so_counters` 分配。
4. `load_provoking_last` 固定为 0（D3D 恒用首个顶点着色）。`load_rasterization_stream` 固定值 0 只适用 D3D10 的单输出流；多流时按 D3D11 的 `RasterizedStream` 读顶点参数缓冲的保留字，选送光栅化的流，见[几何着色器实例化与多流](../../../d3d11/pipeline/gs-instancing-streams/design.md)。

### 原子返回值转交区

主 GS 把结果被用到的原子返回值写给 rast 的机制和地址公式见[原子返回值的转交](../../../vulkan/gs-tess-so/geometry/design.md#原子返回值的转交)，这里只写 gallium 填 `poly_geometry_params::atomic_results_heap` 的规则。`atomic_result_words` 为 0 时字段保持初始化时的 0，不分配、不改 NIR 与绘制命令。

- 数量在 CPU 上已知的直接绘制（含带图元重启的带索引直接绘制）：按 64 位计算 `input_primitives × atomic_result_words × 4`，从本批 heap 为这笔绘制单独切一块；图元重启只按 CPU 上界预留。另在 `batch->pool` 建 `bottom = 0`、`size = 转交区字节数` 的 `poly_heap` 描述符。转交区超过 32 位，或它与原有各块按 16 字节对齐后超过 64 MiB 时按 `PAN_GS_SKIP_TOO_LARGE` 整笔跳过。换批判断也把对齐后的转交区计入。区内不清零，rast 只读主 GS 本次写过的位置。
- 数量在 GPU 上的绘制（间接绘制、细分接几何着色器）：字段直接指本批细分 heap 的描述符。转交区紧接本次 setup 的分配之后，不推进 `bottom`；主 GS 与 rast 之间的 count、前缀和、pre-GS 不从这块 heap 分配，因此两边看到同一个 `bottom`。剩余空间不够时 poly 不转交，rast 按既定规则读到 0。
- 动态绘制且 `atomic_result_words` 非 0 时，rast 派发后与流输出一样记 `xfb_unsynced`。下一次 setup 或细分链各级从同一 heap 分配之前，`csf_xfb_barrier` 等记分板槽 2 上的 rast 读完，避免覆盖转交区。直接绘制每笔各有一块，不需要这条额外等待。

## D3D-GSSO-GS-DISP 派发链与屏障

### 流程

1. `panfrost_gs_draw_vbo` 收下这次绘制。`DrawAuto` 先在这里换成一次非索引直接绘制，见[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)。
2. `panfrost_gs_single_draw` 取批次。光栅化被丢弃且这次不写流输出时，整条链不执行；写流输出时链必须执行，因为写出量要更新。丢弃判定只看光栅化丢弃与裁剪全部命中，不看顶点描述符：新批次里顶点描述符要到后面才发出，此刻值是 0。
3. 当前批次的 heap 放不下时换新批次重来。
4. 线程本地存储取各段程序里最大的一个。
5. `panfrost_gs_dispatch` 依次派发：软件变体、count、前缀和、pre-GS、主 GS，然后由 `panfrost_gs_draw_vbo` 绘制一次 rast。
6. 每一级派发之前，补上一级的等待与缓存失效；派发之后不等。命令与屏障见 `csf_launch_gs_compute`、`csf_launch_gs_rast`。
7. 主 GS 只在动态形状派发；count 与前缀和只在输出数量可变且写流输出时派发。
8. 空的软件变体不派发；网格某一维为 0 时不派发。

### 屏障

计算作业与 IDVS 绘制都记在端点记分板槽 2。下一级读取上一级的结果之前，等槽 2 并失效只读缓存。同一批次内流输出写入与后续读取之间的屏障见[流输出](../stream-output/design.md)（`D3D-GSSO-SO-TGT`）。rast 派发后记 `xfb_unsynced` 的第二种情形是数量在 GPU 上且转交原子返回值：它保证下一笔 setup / 细分分配不会提前覆盖本次转交区，见上面的[原子返回值转交区](#原子返回值转交区)。

## D3D-GSSO-GS-LOG 绘制日志

- `panfrost_gs_log_draw` 每次带几何着色器的绘制输出一行 `GS draw #N`，内容包含形状、绘制形态、各级数量、派发了哪几级、各缓冲的 GPU 地址与已用量。
- `pan_gs_fmt_dispatch` 给出派发级数的写法。静态拓扑是软件变体加 pre-GS 两级；动态拓扑增加主 GS；输出数量可变且写流输出时再增加 count 与前缀和。
- 前 16 次每次一行，之后每 256 次一行；写流输出的绘制另外按自己的计数限次，前 16 次、之后每 64 次，行里带 `SO draw #N`。
- GPU 故障时按行尾的地址对出是哪一级用的缓冲。
- 设置 `RK_GS_DEBUG=4` 时每次绘制都输出一行。

## 依赖的原因

- 依赖 `src/poly` 的拆分（无文档号）：Mali 没有几何着色器阶段，四段程序的划分与形状判定都在 poly 里；驱动只负责编译、参数与派发。
- 依赖 panfrost 的批内存池与每批 heap（`D3D-GAL-PANF`）：参数缓冲与四段程序用的缓冲要跨绘制复用，并随批次释放；换批次时数量与地址都要重新计算。
- 依赖 kmod 的提交与栅栏（提交 `UMC-KMOD-SUB`，栅栏 `UMC-KMOD-SYNC`）：各级计算作业和 rast 都要经同一个批次提交给内核驱动。
- 被[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）、[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)（`D3D-GSSO-INST`）、[邻接图元](../adjacency/README.md)（`D3D-GSSO-ADJ`）与[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）依赖：这四条路径都取本模块编译的四段程序与派发链；缺了派发链，这四种形态在开发板上无法验证。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 拆成四段，而不是让硬件执行几何着色器 | 硬件只在顶点着色器里按顶点执行程序，没有图元级的可编程阶段。因此把图元级的处理放进计算作业，末尾再补一次顶点绘制。 | 软件光栅化整条管线 | `pan_gs.c` 的文件头说明 |
| 静态拓扑时不派发主 GS | 主 GS 只写索引缓冲。拓扑在编译时已知时，索引可以静态给出。因此只在动态形状派发主 GS。 | 一律派发主 GS | `poly_nir_lower_gs.c` 的 `poly_nir_lower_gs` |
| 多出来的线程在程序里挡掉 | 网格按线程数计算，派发按整个工作组。工作组末尾会多出线程，让它们继续执行会写坏缓冲。因此在程序开头按参数缓冲里的网格判线程号并返回；图元重启时派发取上界，实际网格由 GPU 写。 | 按精确网格派发 | `src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_guard_poly_threads` |
| 四段各自是一个 CSO | 主 GS 与 count 只有一个变体；rast 要与普通顶点着色器一样按片元着色器的插值取变体。合成一个 CSO 后两段的取变体规则不同。 | 合成一个 CSO | `pan_gs.c` 的 `panfrost_create_gs_state` |
| 参数放在 GPU 内存加系统值 | 计算程序读不到驱动结构体。因此把三个参数缓冲放 GPU 内存，程序按系统值取地址。 | 把参数编进着色器 | `pan_gs.c` 的 `panfrost_gs_plan_upload` |
| 每批一个 64 MiB heap，CPU 顺序切 | 顶点输出缓冲与索引缓冲要跨绘制复用，随批次释放。CPU 只写参数与索引，heap 只供 GPU 用可以省掉映射。 | 每次绘制单独建缓冲 | `pan_gs.c` 的 `pan_gs_heap_alloc` |
| 索引在 GPU 上取，图元重启在 GPU 上展开 | 照 Asahi 与 PanVK：poly 的顶点参数带索引缓冲地址、宽度与范围，几何链按原拓扑取行；切断值由 libpan 的展开内核处理。CPU 不读索引，不等写者 | CPU 读索引拆顶点表（要等写者、受表大小限制） | `pan_gs.c` 的 `panfrost_gs_vs_sw_nir`、`panfrost_gs_plan_upload`；`pan_csf.c` 的 `csf_gs_setup` |
| 剩下无法识别的内部指令时创建失败 | 这类指令进了编译器是断言，板上驱动进程会停止响应。因此在创建阶段判掉，返回失败。 | 携带未知指令继续编译 | `pan_gs.c` 的 `panfrost_gs_unsupported_intrinsic` |
| 跳过按原因分别限次 | 一种形态不支持时会每帧重复出现。每次绘制都记会让日志刷屏，完全不记又看不出第一次。因此每个原因前 4 次、之后每 1024 次记一条。 | 每次绘制都记 | `pan_gs.c` 的 `pan_gs_skip` |
| 丢弃判定不看顶点描述符 | 新批次里顶点描述符要到后面才发出，取批次时值是 0。用它判断会让整条链在第一步返回，绘制被静默丢弃。因此只判光栅化丢弃与裁剪全部命中。 | 沿用带顶点描述符判断的函数 | `pan_cmdstream_gs.c` 的 `panfrost_gs_single_draw` |
| 软件变体只在有索引时读索引缓冲 | 选择指令两边都求值。非索引绘制的索引缓冲地址是 0，读 0 照样发出，板上触发页错误、故障地址 0。poly 的 `poly_nir_load_vertex_id` 把读放进"索引宽度非 0"的分支 | 用选择指令在索引与线程号之间取值 | `src/poly/nir/poly_nir_lower_vs.c` |
| 写外部内存的顶点阶段绑内部直通几何着色器 | 软件变体按派发网格取顶点号，每个顶点每个实例（带索引时每个索引）写一次；硬件顶点着色会为无效索引投机执行，写多算 | 照旧走硬件顶点着色器：副作用多执行，应用查不出来 | `pan_sidefx.h`；`pan_gs.c` 的 `panfrost_gs_passthrough_state` |
| 直通几何着色器与应用的几何着色器共用拆分与编译 | 两者都是几何着色器 NIR，拆分、四段编译与失败判定不需要第二套 | 另写一条只有软件变体加 rast 的短链：要复制形状判定与参数上传 | `pan_gs.c` 的 `pan_gs_build_programs` |
| 直通生成器与 poly 胶水与 PanVK 共用 | 同一份 src/poly、同一个 GPU，两份逐字相同的胶水改一处遗漏另一处；GL 的 `nir_create_passthrough_gs` 不补位置、跳过 LAYER 与 VIEW_INDEX、不抄裁剪与剔除个数 | 借 GL 生成器加改名与补抄 | `src/panfrost/compiler/pan_nir_poly.c`；Asahi 的 `hk_nir_passthrough_gs` |
| 走不了几何链的绘制丢弃并写原因 | 改回硬件顶点着色器副作用就多算，且应用查不出来 | 静默退回硬件顶点着色器 | `pan_gs.c` 的 `panfrost_gs_draw_supported` |
