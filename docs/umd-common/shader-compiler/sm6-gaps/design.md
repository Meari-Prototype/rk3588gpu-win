# 着色器模型 6.x 编译缺口的设计

本文件写四项的硬件查证、做法与设计选择：类型化资源上的 64 位原子、顶点等图形阶段的子组运算、FP16 的编译产出，以及 SPIR-V 长向量（表示、逐分量与归约两个框架、长向量常量、`native_vector_sizes_mask` 的取值、能力的两道关、循环合并的条件与位置、数组下标降低的次序与阈值、移植时与上游的差异）。字段、日志行、选项、入口函数与上游来源见 [reference.md](reference.md)，单测、探针、读数与测量见 [testing.md](testing.md)。

- 文档号：`UMC-CC-SM6`。

## 类型化资源上的 64 位原子

### 硬件与参考

- Valhall 第 10 代有 64 位原子指令。D3D12 语料编出的 Mali 二进制里，纹理上的原子是 `ATOM_RETURN.i64`，纹素地址由 `LEA_TEX` 按纹理描述符求出；缓冲上的原子同样是 `ATOM_RETURN.i64`，地址由 `LEA_BUF` 求出；比较交换是 `ATOM_RETURN.i64.compare.axchg`。各份语料的指令条数与二进制大小见 [testing.md](testing.md)。
- D3D12 规定类型化资源上的 64 位原子使用 `R32G32_UINT`："Typed resources used in 64-bit integer operations must be declared with HLSL type `int64_t` or `uint64_t` and have format `R32G32_UINT`." [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_Int64_and_Float_Atomics.md:125-127]。三项 64 位原子都是 6.6 的可选能力 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_Int64_and_Float_Atomics.md:556-563]。
- 翻译库 dxil-spirv 对这类资源一律声明 `R64ui` 的存储图像或存储纹素缓冲："The component type in DXIL is u32, even if the resource itself is u64 in meta reflection data ... Always use R64UI here." [参考: ext-src/dxil-spirv/dxil_converter.cpp:1883-1887]，并声明 `Int64ImageEXT` 能力 [参考: ext-src/dxil-spirv/dxil_converter.cpp:1776-1779]。
- PanVK 在第 9 代起报告 `VK_EXT_shader_image_atomic_int64` 与 `shaderImageInt64Atomics`，`R64_UINT` 与 `R64_SINT` 按 8 字节步长使用硬件格式 `RG32UI`，R64 图像的读写与原子降成 64 位全局访问（`src/panfrost/compiler/pan_nir_lower_image_64bit.c`）。上游同样写法 [参考: ext-src/mesa-main/src/panfrost/lib/pan_format.c:449-451]。

### 做法

1. 翻译库按上面的规则输出 `R64ui` 图像与 `Int64ImageEXT`，本驱动不改翻译。
2. 内部逻辑设备启用 `shaderImageInt64Atomics`。未启用时，`panvk_d3d12_spirv_caps_supported` 拒绝这份码流，原因行写出 `OpCapability Int64ImageEXT (5016)`。
3. D3D12 前端仍按 `R32G32_UINT` 写纹理与纹素缓冲的描述符，不另建 R64 视图。
4. 1004 的 `AtomicInt64OnTypedResource` 在表值的 `image_int64_atomics` 为真、且报出的最高档不低于 6.6 时报告为真（`d3d12_sm_answer_typed_int64`）。回答规则与原因行归[16 位与 64 位运算](../../../d3d12/sm6/int64-fp16/design.md)。

不另建 R64 视图的两项前提，按代码核实：

| 前提 | 核实结果 |
|---|---|
| 两种格式的描述符相同 | `R32G32_UINT` 与 `R64_UINT` 的格式字都是 `RG32UI`；纹素缓冲的步长由 `pan_buffer_texture_emit` 按格式块大小取，`R32G32_UINT` 的块大小是 8 字节，与 `R64_UINT` 相同 |
| 原子作用在未压缩的纹素上 | 带 UAV 标志的资源带存储用途。`panvk_image_can_use_afbc` 遇存储用途返回假，`pan_mod_afbc_test_props` 对 `PAN_BIND_STORAGE_IMAGE` 返回不支持。D3D12 纹理提交时的布局掩码是全部布局，挡住 AFBC 的是存储用途 |

## 顶点、外壳、域、几何阶段的子组运算

### 硬件与参考

当顶点着色器在硬件顶点阶段（IDVS）上执行时，子组运算的结果有两个问题：

1. 投机执行：硬件会为不存在的索引发起顶点调用，这些调用也占通道。上游因此不报告顶点阶段："The HW may spawn VS invocations for non-existing indices, which could be observed through subgroup ops (though the user can observe them through infinte loops anyway), so subgroup ops can't be supported in VS." [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_physical_device.c:1061-1068]。第 13 代起硬件不再投机引用无效索引 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_physical_device.c:336-337]。
2. 两段拆分：第 9 代起顶点着色器缺省按 IDVS 编（`bi_should_idvs`："Otherwise, IDVS is usually better"）[参考: ext-src/mesa-main/src/panfrost/compiler/bifrost/bifrost_nir.c:1161-1178]。第 12 代以前，同一份 NIR 编成位置段与 varying 段两个二进制，分两次执行 [参考: ext-src/mesa-main/src/panfrost/compiler/bifrost/bifrost_nir.c:1569-1576]。两次执行的通道组成可以不同，由子组运算得出的位置与 varying 因此不一致。

Arm 关于 IDVS 的公开说明未取得：站点拒绝自动访问。两段拆分的依据仅取自 mesa 的代码与注释。

D3D 要求除四元组以外的波操作在所有阶段可用："All non-quad related Wave Intrinsics are available in all shader stages." [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:16]。D3D12 的 6.0 判定只要求片元与计算两个阶段，与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9798-9800]。

其他驱动：Asahi 的 Honeykrisp 报告全部图形阶段 [参考: ext-src/mesa-main/src/asahi/vulkan/hk_physical_device.c:845-846]，它的几何与细分同样由 poly 模拟。Arm 官方驱动在 Mali-G610 上报告哪些阶段，未查到：vulkan.gpuinfo.org 拒绝自动访问，没有取得报告。

### 与通道组成有关的子组运算

判断函数是 `panvk_nir_uses_lane_dependent_subgroup_ops`，计入下列指令：

- 带 `NIR_INTRINSIC_SUBGROUP` 语义的 intrinsic：`ballot`、`read_invocation`、`read_first_invocation`、`elect`、`vote_*`、`shuffle*`、`reduce`、`inclusive_scan`、`exclusive_scan`、`quad_*` 等。
- 读通道号、五个子组掩码、子组号与子组个数的系统值。它们不带上述语义，但 `WaveGetLaneIndex` 一类的值同样随通道组成变化。系统值尚未降成 intrinsic 时，按系统值变量的 `load_deref` 识别。
- 不计入 `load_subgroup_size`：它是常量 16（`pan_subgroup_size`）。

判断在 `panvk_lower_nir` 之前、收集 `writes_memory` 的同一处进行。当后端的 `bi_lower_subgroups` 执行之后，子组运算已换成后端的形状，无法识别。

poly 里有一份相同集合的判断（`poly_nir_lower_gs.c` 的 `is_lane_dependent_op`）：poly 由 Vulkan 与 gallium 共用，不能包含 PanVK 的头文件。两处注释写明须同步修改。

### 顶点与域着色器改在计算上执行

条件：着色器用了与通道组成有关的子组运算，并且物理设备报告的 `subgroupSupportedStages` 含该阶段（顶点着色器看顶点位，域着色器看细分求值位）。

1. 编译时，`lane_ops_gather` 置着色器的 `uses_lane_ops`，多编一份软件变体。`uses_lane_ops` 仅在阶段位含该阶段时置真，并随着色器序列化。
2. 绘制时，`cmd_gs_bind_passthrough` 绑不带流输出的内部直通几何着色器，派发链的第一步执行软件变体。
3. 编译与绘制都调用 `panvk_vs_compute_route_needed`：写内存一项与子组一项取"或"，写内存一项的行为不变。派发链与直通几何着色器见[有副作用的顶点阶段](../../../vulkan/gs-tess-so/vs-side-effects/design.md)。

软件变体按 1×1×1 工作组派发，允许硬件把相邻工作组并进同一个子组（`allow_merging_workgroups`）。每个通道对应一个真实的顶点调用，结果按计算着色器的子组规则确定。

当阶段位不含该阶段时（几何链不可用），着色器仍按硬件顶点阶段编译，不拒绝，并写一行降级原因。原因：D3D12 的 `WaveOps` 不能按阶段部分回答，拒绝建管线会让仅在顶点着色器里用一次波操作的应用整体失败。

物理设备的 `subgroupSupportedStages` 是编译环境（`panvk_shader_compile_env.h`）的一项，随编译环境进 `pipelineCacheUUID`、`shaderBinaryUUID`、着色器缓存键（`panvk_hash_state`）与导出的二进制。当 `RK_VK_GS` 不同的两个进程共用一个管线缓存或交换着色器二进制时，不计入会使一个进程按另一组阶段位编出的着色器被读回，绘制时的选路与报告的阶段位不符。两个 UUID 含阶段位的依据见[磁盘着色器缓存](../disk-cache/design.md)的"PanVK 两个 UUID 里的编译环境"。

### 阶段位的报告

当几何链可用时（`panvk_has_geometry_shaders`：仅第 10 代且 `RK_VK_GS` 不为 0），`subgroupSupportedStages` 另加顶点、外壳、域、几何四个阶段。取值见 [reference.md](reference.md)。四个阶段的依据：

| 阶段 | 依据 |
|---|---|
| 顶点、域 | 用了与通道组成有关的子组运算时改在计算上执行（上一节） |
| 外壳 | 外壳着色器在 poly 里本来是计算：一个补丁一个工作组，调用是组内的线程，派发时不合并工作组（`poly_nir_lower_tess.c`）。输出控制点不超过 16 个时一个补丁在一个子组里，17～32 个时跨两个子组 |
| 外壳（D3D12 补丁常量段） | 翻译库把补丁常量函数放在 0 号调用里执行，这一段的波里仅有 1 个活动通道 [参考: ext-src/dxil-spirv/dxil_converter.cpp:8133-8222] |
| 几何 | count 段与主 GS 是计算；rast 段重算的子组结果由主 GS 转交（下一节） |

细分阶段与几何着色器共用一个开关：开关关着时细分不报告，两个细分阶段的位也不报告。当几何链不可用时（第 12、13 代，或 `RK_VK_GS=0`），仅报告片元与计算（打开网格开关时另有网格阶段）。

D3D12 一侧不改翻译与内部设备：阶段位由 `panvk_d3d12_internal_shader_caps` 从物理设备属性取；判定规则不变（6.0 仅看片元与计算）；仅 `d3d12_sm_inputs_for_arch` 的表值按架构随之改变。

### 几何着色器子组结果的转交

rast 段为每个输出顶点重新执行几何着色器。主 GS 是 64×1×1 工作组的计算作业，rast 段是 IDVS 的位置段，同一次调用在两边落在不同的子组与通道上，rast 段重新计算的 ballot、reduce、通道号与主 GS 不同。

做法按原子返回值的转交（见[几何着色器模拟的设计](../../../vulkan/gs-tess-so/geometry/design.md)的"原子返回值的转交"）：

1. 主 GS 在每条结果被用到的子组运算之后，把结果写进转交区；rast 段在同一位置换成读回的值。
2. 子组运算与原子按指令次序共用一个序号，字数并入 `atomic_result_words`，上限 1024 个字两者合计。超出上限时编译写一行警告。
3. 每条结果占 分量数 ×（64 位时 2，否则 1）个字；布尔与 8、16 位的结果按 32 位存。
4. 受 `poly_gs_debug::forward_atomic_results` 一项控制。gallium 同样打开这一项，因此 gallium 的几何着色器同样转交（gallium 一侧未运行单测）。

count 段不转交：count 段与主 GS 用同一个 64×1×1 工作组形状、同一套调用号（`calc_unrolled_id`）与同一个派发网格，count 段又是主 GS 去掉输出与内存写后的副本，第 k 次调用在两段落在同一个子组的同一个通道上，结果相同。

没有子组运算的几何着色器，三段 NIR 与没有这项时逐字相同。原先为空的主 GS 有了子组运算之后多了转交写，不再为空，驱动按二进制非空派发。

## FP16 的编译产出

### 硬件与现状

- Valhall 第 10 代有打包的 FP16 运算（例如 `FMA.v2f16`）。向量化上限是 16 位两个分量（`bi_vectorize_filter`）。
- D3D12 翻译时打开 `MIN_PRECISION_NATIVE_16BIT`，`min16float` 与 `float16_t` 都译成真 16 位运算。没有打开 `STORAGE_INPUT_OUTPUT_16BIT`（vkd3d-proton 同样不用），翻译库把 16 位的阶段输入输出展成 32 位并加 `RelaxedPrecision` [参考: ext-src/dxil-spirv/dxil_converter.cpp:9366-9378]。
- 不做降低时，顶点着色器把 mediump 输出按 32 位写，片元着色器按 32 位读、读后转成 16 位（`bi_emit_load_vary` 与 `bi_emit_store_vary`）。第 10 代起，顶点着色器与片元着色器在同一批里编译时，两段约定的 mediump varying 槽改按 16 位读写，见下面的"顶点输出的 16 位 varying"。

### 纹理与图像结果的 16 位折叠

`bi_opt_16bit_tex_image` 调用 NIR 的 `nir_opt_16bit_tex_image`，选项按 ir3 的写法 [参考: ext-src/mesa-main/src/freedreno/ir3/ir3_nir.c:1782-1792] 取：

| 选项 | 取值 | 原因 |
|---|---|---|
| 接入位置 | `bifrost_compile_shader_nir` 里 `bi_optimize_nir` 之前 | 此时纹素缓冲已由 `bifrost_lower_texture_late_nir` 降成按地址读写，不参与折叠（按地址的读写仅支持 32 位结果）；折叠留下的 `mov` 由其后的优化去掉 |
| 架构 | 第 10 代起 | 与报告 `shaderFloat16` 的架构相同 |
| 纹理与图像的结果类型 | 仅浮点 | 当 32 位整数纹素转成 16 位整数寄存器格式时，硬件是截断还是饱和没有资料可查，而 `u2u16`、`i2i16` 要求截断 |
| 写图像的数据 | 折叠 | 16 位到 32 位的扩宽是精确的，整数与浮点写数据都折叠；`bi_emit_image_store` 按源类型取 `F16`、`U16` 或 `S16` 寄存器格式 |
| 舍入方式 | `nir_rounding_mode_undef` | Valhall 的纹理与图像指令（`TEX_SINGLE`、`TEX_FETCH`、`LD_TEX`）没有舍入方式字段。规定了 16 位舍入方式的着色器与显式的 `f2f16_rtz`、`f2f16_rtne` 不折叠 |
| 16 位纹理坐标等源 | 不折叠 | 硬件不支持 16 位纹理坐标 |

读数见 [testing.md](testing.md)：已有语料里仅两份 16 位片元着色器变化，各少 2 条指令，寄存器数不变。

### 顶点输出的 16 位 varying

#### 硬件与参考

- 两段按各自的位宽读写 varying，中间没有换算。顶点着色器按寄存器原样写：源是 16 位时按 F16 写，否则按 32 位写（`bi_emit_store_vary`）。片元着色器的 `LD_VAR_BUF` 按自己的读法取源格式：仍带 mediump 标记的读取 `src_f32`，16 位的读取 `src_f16`（`bi_emit_load_vary`）。当两段对一个槽的位宽不同时，片元着色器从分量 1 起读到错位的半字。
- Mali 没有不做透视校正的插值。按 noperspective 插值的 varying，顶点着色器在写出之前乘以 w（`pan_nir_lower_noperspective_vs`），片元着色器读后再除回。
- 上游的 `pan_nir_lower_mediump_io` 对顶点着色器与片元着色器各自降低，各段只看本段的 mediump 标记；带流输出的着色器不降 [参考: ext-src/mesa-main/src/panfrost/compiler/pan_compiler.c:474-520]。上游只按"本段所有读写都是 mediump 浮点"留出 32 位槽，不排除平直、纹理坐标与 noperspective 的槽 [参考: ext-src/mesa-main/src/panfrost/compiler/pan_compiler.c:387-428]。上游的软件顶点着色器不降（"TODO: mediump IO with SW VS and libpoly"）[参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:1612-1614]，几何着色器的 rast 段降 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:1674-1677]。

#### 做法

适用条件：第 10 代起；同一批编译里恰好是一个顶点着色器加一个片元着色器，没有外壳、域与几何着色器；顶点着色器不带流输出。其余情形两段都按 32 位写、按 32 位读，与不做这项时相同。

1. `compile_shaders` 调用 `mediump_vary16_candidates`，按顶点着色器降低之前的输出变量取候选槽（`pan_nir_mediump_vary16_vs_candidates`）。候选是 `VAR0`～`VAR31` 中输出变量全是 mediump 32 位浮点的槽。一个槽上按分量放了几个变量时，任何一个不是 mediump 浮点，这个槽就不是候选。带流输出时候选为空。
2. 片元着色器先编。I/O 降低之后，`pan_nir_lower_mediump_vary16_fs` 从候选里去掉四类槽：平直插值的槽、当纹理坐标用的槽（这两类由 `bi_fp32_varying_mask` 给出）、有任何一次读不是 mediump 32 位浮点的槽、按 noperspective 插值读的槽。余下的槽改为按 16 位读，读后经 `f2f32` 交给原来的使用者，并清掉 mediump 标记。
3. 片元着色器编完之后，`compile_shaders` 从它的 `info.varyings.input` 取 16 位的槽（`panvk_io16_slots_from_varyings`），与候选取交集，交给顶点着色器。
4. 顶点着色器 I/O 降低之后，硬件变体与软件变体都调用 `pan_nir_lower_mediump_vary16_vs`：这组槽的写先经 `f2fmp` 转成 16 位，再按 16 位写，并清掉 mediump 标记。
5. `pan_nir_collect_varyings` 仍按 `PAN_MEDIUMP_VARY_32BIT` 收集：降过的槽记成 16 位格式，仍带 mediump 标记的读写记成 32 位。记下的格式因此都等于实际读写的位宽。链接、绘制、内部几何着色器的 16 位槽掩码与 D3D12 着色器缓存的配对判定都读这张表。

软件变体与硬件变体用同一组槽。当绘制改由软件变体执行时，直通与多边形模式几何着色器按硬件变体的 varying 输出表取 16 位槽，rast 段把这些槽按 16 位写出（见[几何着色器模拟的设计](../../../vulkan/gs-tess-so/geometry/design.md)的"内部几何着色器的 16 位槽"）。软件变体若仍按 32 位写，rast 段收窄时取到的是 32 位浮点的低半字。poly 的顶点输出缓冲按每个分量 32 位存放，软件变体的 16 位值在写入之前按位零扩展（`panvk_io16.h`）。

`PANVK_SHADER_BINARY_FORMAT_VERSION` 为 11。版本 9 起采用本节的 16 位约定，序列化的格式与版本 8 相同；版本号计入三个 UUID，版本 8 的缓存里按 32 位写这些槽的顶点着色器因此不再被读回，不会与新编出的按 16 位读的片元着色器配成一对。版本 10 起片元着色器的二进制在各变体之前多写重心坐标的三项（是否读重心坐标、按顶点读的输入槽与重心坐标的 varying 槽，见[几何着色器模拟的设计](../../../vulkan/gs-tess-so/geometry/design.md)的"重心坐标与按顶点取值的展开"），版本 9 的数据按版本 10 读会错位。版本 11 起编译环境多一个字节 `subgroupSupportedStages`（支持子组操作的着色器阶段，它改变编译结果），版本 10 及以前的二进制不再命中。

限制：单独编译的顶点着色器或片元着色器（着色器对象、图形管线库分段编译）不降。原因：另一段不在同一批里，无从得知它按什么位宽读写。

片元着色器读重心坐标或按顶点读输入时同样不降，顶点着色器随之按 32 位写。原因：这笔绘制经几何链按图元展开，片元着色器读的是 rast 段写的值（各角的输出与按顶点副本），顶点着色器与片元着色器之间没有同批选槽的交接。

#### D3D12 按段缓存的配对

D3D12 前端把顶点着色器与像素着色器按各自的键分别缓存，键里只有本段的签名表。当一个顶点着色器先后配两个像素着色器时，两段都命中的那一对可能来自两次不同的编译：顶点着色器按像素着色器 A 选出的槽写 16 位，像素着色器 B 却按 32 位读。

因此，两段都命中之后，前端先判这两段能否配成一对：两段都用到的一般槽的分量位宽必须相等，顶点着色器编译时固化的 noperspective 掩码必须等于像素着色器的掩码。不相容时两段按未命中处理，一起重新翻译、编译。判定次序、原因行与计数见[着色器缓存的设计](../../../d3d12/cache/shader-cache/design.md#两段的配对)。

代价：同一个顶点着色器与不同像素着色器的组合反复建管线状态时，不相容的组合每次都重编。

#### 读数

已有语料里仅三份二进制变化，均出自 `fp16_vs_min16`（与 `fp16_vs_half` 编出同一份）配 `fp16_ps_min16`（与 `fp16_ps_half` 编出同一份）：

- 顶点着色器硬件变体：varying 段 21 条指令、12 个寄存器变为 18 条、9 个；位置段不变。
- 片元着色器：指令数与寄存器数不变；读这个槽的 `LD_VAR_BUF_IMM.f16` 的源格式由 `src_f32` 变为 `src_f16`。
- 顶点着色器软件变体：148 条指令、16 个寄存器变为 151 条、18 个。poly 的顶点输出缓冲按每个分量 32 位存放，16 位值写入之前按位零扩展：多了 3 条 `U16_TO_U32` 与 1 条 `MOV.i32`，少了 1 条 `F16_TO_F32`。

数值见 [testing.md](testing.md) 的"FP16 的读数"。

## SPIR-V 长向量

### 长向量的表示

NIR 没有任意长度的向量，长向量也不使用专门的 NIR 指令。SPIR-V 前端在 `vtn_handle_type` 的 `SpvOpTypeVector`、`SpvOpTypeVectorIdEXT` 一段按分量数决定表示：

| 分量数 | `LongVectorEXT` 未声明 | `LongVectorEXT` 已声明 |
|---|---|---|
| 1 | 失败 `Invalid component count for vector type` | 标量 |
| 2、3、4 | NIR 向量 | NIR 向量 |
| 8、16 | OpenCL 且有 `Vector16` 时为 NIR 向量，其余失败 | 在 `native_vector_sizes_mask` 里时为 NIR 向量，否则为数组 |
| 5～1024 的其余取值 | 失败 `Invalid component count for vector type` | 数组 `vtn_base_type_long_vector`，`type->type` 为 `glsl_array_type(base, elems, stride)` |
| 大于 `max_vector_components` | 同上 | 失败 `Vector component count <n> exceeds the target maximum <上限>` |

- `OpTypeVectorIdEXT` 的分量数必须是 32 位整数常量；未声明 `LongVectorEXT` 时一律失败。
- 本项目 `native_vector_sizes_mask` 取 0，因此 5～1024 个分量一律是数组。PanVK 的 `max_vector_components` 是 1024。
- 未声明 `LongVectorEXT` 时，非 OpenCL 环境的 8 与 16 分量向量被拒绝。这与上游的行为一致：这两种长度只在 OpenCL 的 `Vector16` 下合法。

### 逐分量框架与归约框架

长向量的运算分两类，各用一个框架。两者都在 `spirv_to_nir.c`，结构在 `vtn_private.h`。

- 逐分量：`vtn_handler_ctx`（`vtn_handler_prepare`、`vtn_handler_start`、`vtn_handler_finish_value`）。任一操作数是长向量时，在原来的标量写法外包一个循环，循环变量是分量下标；每次迭代从各源数组取一项，把计算结果写进目的数组。操作数都不是长向量时不建循环，生成的 NIR 与原来相同。
- 跨分量：`vtn_reduction_ctx`。用于 `OpDot`、`OpAll`、`OpAny`、整数点积、GLSL.std.450 的 `Length` 与 `Distance`、几何运算（`Normalize`、`FaceForward`、`Reflect`、`Refract`）里的点积，以及子组表决。循环里把每个分量的结果累加进一个累加变量，循环结束后取累加值。
- 逐分量框架要在 `prepare` 一步取得全部源，降精度（`mediump`）要在每个分量取出之后做。因此 `vtn_alu.c` 按主线原样补进 `vtn_collect_ssa_sources` 与 `vtn_downconvert_ssa_sources` 两个助手。
- 用逐分量框架的还有：`OpBitcast`（按分量重组）、多结果 ALU（`IAddCarry`、`ISubBorrow`、`UMulExtended`、`SMulExtended`）、`OpSelect`、子组操作、函数调用的长向量参数与返回值、`DebugPrintf` 的长向量参数。
- 图像坐标、写入的纹素值与采样坐标是长向量时，只取用到的前几个分量组成 NIR 向量，不建循环。

### Intel 子组移位

`OpSubgroupShuffleUpINTEL` 与 `OpSubgroupShuffleDownINTEL` 有两个值操作数（上移时是前一段与当前段，下移时是当前段与下一段）和一个移位量。处理分三层：

1. SPIR-V 前端（`vtn_subgroup.c`）把它们翻成 NIR 指令 `shuffle_up_intel`、`shuffle_down_intel`：第 0、1 号源是两个值，第 2 号源是 32 位移位量，结果与值源同为 `src0` 的位宽与分量数。`vtn_build_subgroup_instr` 与 `vtn_build_subgroup_intrinsic` 为此有第二个值源 `src1`；有 `src1` 时移位量放在第 2 号源，否则放在第 1 号。其余子组运算不带 `src1`。
2. 长向量走逐分量框架：循环里对 `src0`、`src1` 取同一个分量，每个分量一条 1 分量的新指令。`src0` 与 `src1` 必须都是长向量且长度相同，否则 `vtn_fail`，原因串是 `Long-vector subgroup ops currently require all vector operands to be long vectors` 或 `Long-vector subgroup operands must have matching lengths`。
   - 两个值操作数类型不同的码流能通过 `spirv-val`（Vulkan SDK 1.4.363，`--target-env vulkan1.3`）。前端在这两条检查之前先以 `vtn_assert(src1->type->type == src0->type->type)` 拒绝，翻译失败，不会解引用空指针。
   - 类型相等不保证两个操作数同为长向量。长向量在 NIR 里的类型是 `glsl_array_type(元素类型, 分量数, 步长)`（`spirv_to_nir.c` 的 `OpTypeVector` 一支），带 `ArrayStride` 的 `OpTypeArray` 也按 `glsl_array_type(元素类型, 长度, 步长)` 取类型。八分量 `uint` 长向量与带 `ArrayStride 4` 的八元素 `uint` 数组因此是同一个 glsl 类型，类型断言放过，再由第一条 `vtn_fail` 拒绝。这条检查有实际可达的输入，单测 `subgroup_shuffle_up_intel_array_src1` 覆盖（见[测试](testing.md#longvector)）。两条检查的写法与上游相同。
3. `nir_lower_subgroups` 的 `lower_intel_shuffle` 把新指令拆成两次 `shuffle` 加一次 `bcsel`：上移改写成下移（移位量取子组大小减移位量），下标为本通道号加移位量，下标小于子组大小时取第一个值的 `shuffle`，否则取第二个值在下标减子组大小处的 `shuffle`。这一步不看 `lower_*` 选项；驱动设了过滤回调（`filter`）时，只在回调对这条指令返回真时执行。

Mali 后端在 `bifrost_compile.c` 的 `bifrost_preprocess_nir` 调 `nir_lower_subgroups`，打开 `lower_shuffle`，并设过滤回调 `bi_lower_subgroups_filter`。`nir_shader_lower_instructions` 把替换出的指令插在原指令之后，并从原指令的位置继续遍历，拆出的两次 `shuffle` 在同一趟里再经过滤回调判定：

- `shuffle_up_intel`、`shuffle_down_intel` 不是 `shuffle`，回调对它们返回真，总被拆开。交给指令选择的 NIR 里没有 `shuffle_*_intel`。
- 架构号不小于 9（Valhall），且拆出的 `shuffle` 为 16 位或 32 位、总宽不超过 4 个 32 位字时，回调返回假，这两次 `shuffle` 不降低，原样交给 `bi_emit_intrinsic` 的 `nir_intrinsic_shuffle` 一支，由 `bi_emit_shuffle` 直接编成 `CLPER`。
- 架构号小于 9（Bifrost），或位宽、总宽不符合上一条时，回调返回真，这两次 `shuffle` 在同一趟里按 `lower_shuffle` 降低，交给指令选择的 NIR 里没有未降的 `shuffle`。

发散分析、位宽降低（`nir_lower_bit_size`）、一致子组优化与值域分析认这两条指令，做法与 `shuffle_up`、`shuffle_down` 相同。

依据：上游 mesa 合并请求 40376（"spirv, nir, intel: Lower ShuffleUpINTEL and ShuffleDownINTEL to intrinsics"）的三个提交。指令定义 [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/a2cbdfbde336.patch:43-44]，`lower_intel_shuffle` [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/a2cbdfbde336.patch:87-121]；Intel 后端位宽回调的两行 `case` [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/dcba49d7ef1b.patch]；前端改发新指令与移位量的源号 [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/f07138f2444c.patch:42,111]。长向量一支的 `src1` 照上游长向量合并请求 45181 的子组补丁写 [参考: ext-src/mesa-mr45181/0028-spirv-Handle-long-vector-subgroup-ops.patch:83-86]。

与上游的差异：本项目的 `vtn_build_subgroup_instr` 仍对既非向量也非标量的类型逐元素构造（上游合并请求 40356 把这一支改成断言，本项目没有移植这一改动 [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/b494faa12dda.patch]），这一支按现有写法同时传 `src1` 的对应元素。

### 长向量常量

长向量常量在 NIR 里也是数组，用到时先写进一个函数临时数组（物化）。同一个 SPIR-V 块里多次用到同一个常量时只物化一次，缓存是 `vtn_builder` 的 `long_vector_constant_cache`。

当一个块里物化的数组被另一个块使用、而前一个块不支配后一个块时，后一个块会读到没有写入的数组 [推断]。因此每个 SPIR-V 块开始时与写 phi 源之前，都调 `vtn_reset_long_vector_constant_cache` 清空缓存，下一次用到时重新物化。代价：同一个常量在多个块里各物化一次。

### `native_vector_sizes_mask` 取 0

当 8 或 16 分量的长向量保留为 NIR 向量时，Mali 后端仍要把它拆开：Bifrost 与 Valhall 的向量化上限是 4 个分量，`bifrost_compile.c` 的 `bi_vectorize_filter` 对多于 4 个分量的向量返回假。因此本项目取 0，与上游 anv 相同（anv 只给 `max_vector_components`）。8 与 16 分量的长向量因此同样是数组与循环，循环展开之后与按分量写的结果相同。

### 能力的两道关

`spirv_to_nir` 处理 `OpCapability` 时有两种结果：

- 失败：能力不在 `implemented_capabilities`（前端是否认识这项能力）时，`vtn_fail` 写 `Unimplemented SPIR-V capability: <名字> (<编号>)`。`LongVectorEXT` 在 `implemented_capabilities` 里，另有两条专门的检查：环境不是 Vulkan 时失败；`max_vector_components` 小于 1024 时失败，原因串是 `VK_EXT_shader_long_vector requires max_vector_components to be at least 1024`。
- 警告：能力不在 `spirv_to_nir_options` 的 `capabilities`（驱动允许的能力）时，只写 `vtn_warn` 的 `Unsupported SPIR-V capability: <名字> (<编号>)`，照样启用这项能力并继续翻译。

因此 `capabilities` 不是拒绝点，真正的关是 `implemented_capabilities` 与 1024 的检查。驱动一侧另有两处：

- Vulkan 运行时：`vk_physical_device_get_spirv_capabilities` 按物理设备的特性填 `capabilities`，`longVector` 为真时打开 `LongVectorEXT`。这段代码由 `vk_physical_device_spirv_caps_gen.py` 按 `vk.xml` 的 `spirvcapability` 一节生成。PanVK 报告 `longVector`，长向量着色器不再触发上面的警告。
- D3D12 编译入口：`panvk_d3d12_spirv_caps_supported`（`panvk_d3d12_shader.c`）按内部逻辑设备启用的特性核对码流声明的能力，未启用时返回 `VK_ERROR_FEATURE_NOT_PRESENT`。内部设备启用长向量的条件见[着色器模型 6.9](../../../d3d12/sm6/sm69/design.md)。

### 循环合并

逐分量框架为每条长向量运算各建一个循环。一个表达式有几条运算，就有几个相邻的循环，中间结果放在函数临时数组里。`nir_opt_loop_fuse`（`src/compiler/nir/nir_opt_loop_fuse.c`）把满足下列全部条件的相邻两个循环合成一个：

1. 两个循环都是 `for (i = 0; i < limit; i++)` 的形式：循环头只有下标的 phi 与比较，循环体是一个基本块，以下标加 1 结尾，除下标外没有跨迭代的值。
2. 两个循环的上限是同一个正的常量。
3. 两个循环之间的指令都能移到第一个循环之前。
4. 第二个循环读第一个循环写的函数临时变量或着色器临时变量时，读的是同一次迭代写的同一个元素。读相邻元素（例如 `i + 1`）时不合并。
5. 访问不带 `coherent` 或 `volatile`。
6. 循环体只含 ALU、`load_const`、deref、`load_deref` 与 `store_deref`；含其它 intrinsic（例如 barrier）时不合并。

#### 在 Mali 优化循环里的位置

`bi_optimize_loop_nir`（`bifrost_compile.c`）在 `nir_lower_vars_to_ssa` 之后调 `nir_opt_loop_fuse`。这与上游 intel 的 `brw_nir_optimize` 是同一个位置：两边都在 `nir_split_array_vars`、`nir_shrink_vec_array_vars` 与 `nir_lower_vars_to_ssa` 之后，循环结构相同。PanVK 的 `pan_optimize_nir`、`pan_preprocess_nir` 与最终编译的 `bi_optimize_nir` 都经过这个循环。

没有长向量的着色器不产生满足上述条件的相邻循环，二进制不变：D3D12 的着色器单测（计算 37 条、图形 19 条）、PanVK 的着色器单测（13 条）与离线语料（1518 条管线）加入循环合并前后的二进制逐条相同。

### 数组下标的降低次序与阈值

长向量的逐分量循环展开之后，数组下标都是常量，数组再由 `nir_lower_vars_to_ssa` 消去。不展开时，下标是循环变量，函数临时数组要另行降低。PanVK 的 `panvk_preprocess_nir` 先调 `pan_optimize_nir`，再调 `pan_preprocess_nir`，次序如下：

1. 循环展开：`nir_opt_loop_unroll` 按 `force_indirect_unrolling` 强制展开带间接下标的循环，其中含 `nir_var_function_temp`；强制展开受 `max_unroll_iterations = 32` 限制（`bifrost_compile.h`）。
2. 降到 scratch 或 if-else 树：`bifrost_preprocess_nir` 调 `nir_lower_vars_to_scratch`，阈值 256 字节。大小不超过 256 字节的数组保留为变量，由 `nir_lower_indirect_derefs_to_if_else_trees` 降成 if-else 树；大于 256 字节的降到 scratch（`nir_lower_scratch.c` 按 `var_size <= size_threshold` 保留）。
3. 大小的计法：Valhall（架构 9 及以上）用 `glsl_get_vec4_size_align_bytes`，因为打包的线程局部存储不能跨 16 字节边界。`float` 数组每项按 16 字节计，因此 16 个分量的 `float` 长向量恰为 256 字节，按第 2 条保留为变量；多于 16 个分量的超过 256 字节，降到 scratch。

测量结果（架构 10，`x * 2 + 1` 的逐分量运算，存储缓冲读写，数据见 [testing.md](testing.md) 的"代码规模"一节）：

- 33 个分量以内全部展开，没有循环，没有 scratch。原因是 `nir_opt_loop` 先剥出一次迭代，剩下 32 次在 `max_unroll_iterations` 之内 [推断]。
- 34 个分量起保留两个循环，间接下标的函数临时数组降到 scratch；scratch 的大小是 4 个数组 × 分量数 × 16 字节。
- 64 与 1024 个分量时两个循环没有合并：两个循环之间有常量数组初始化的 `store`，不能移到第一个循环之前 [推断]（依据是 `.pnir` 转储）。

阈值 256 与上限 32 是 Mali 编译器原有的取值，本模块不改。

### `DebugPrintf` 的参数布局

`DebugPrintf` 的参数由前端 `vtn_handle_debug_printf` 打包成一个参数结构，`nir_lower_printf` 把结构的各字段写进 printf 缓冲，主机一侧由 `u_printf_impl`（`src/util/u_printf.c`）按 `u_printf_info` 的 `arg_sizes` 解出。写入一方的布局必须与读取一方相同。`u_printf_impl` 的读法：

- 每读完一个参数，读位置加上这个参数的 `arg_sizes`，再按 4 字节对齐。
- 向量参数的元素步长是 `arg_sizes` 除以分量数，元素紧排；三分量向量按四分量的步长读。

写入一方因此按下面的规则排布，一条 printf 记录是 4 字节的格式字符串编号，后面是参数区：

| 参数 | `arg_sizes` | 在参数区里的位置 |
|---|---|---|
| 标量与 2、4 分量向量 | 位宽 × 分量数 / 8 | 起点按 4 字节对齐，分量紧排 |
| 三分量向量 | 按四分量计 | 同上，第四个分量的位置留空 |
| 布尔标量与布尔向量 | 每个分量按 32 位计 | 参数结构里是布尔字段，写进缓冲时经 `nir_b2i32` 扩成 32 位整数，按 `%u` 打印为 0 或 1 |
| 长向量 | 元素位宽 × 分量数 / 8，布尔元素按 32 位计 | 参数结构里是标量数组，起点按 4 字节对齐，`nir_lower_printf` 逐个元素写，第 e 个元素在起点加 e 个元素尺寸处 |

- 参数区的总长是各参数按上表逐个累加、每加一个按 4 对齐的结果（`nir_lower_printf.c` 的 `printf_args_size`）；`nir_lower_printf` 在缓冲头部的计数器上预留编号 4 字节加这个总长。调试辅助函数 `nir_printf_fmt` 按同一规则计算。
- 例：八分量 8 位长向量后跟一个 32 位标量，`arg_sizes` 为 {8, 4}，元素在参数区 0～7，标量在 8；五分量 16 位长向量后跟一个 32 位标量，`arg_sizes` 为 {10, 4}，元素在 0、2、4、6、8，标量在 12。
- OpenCL 的 `printf`（`vtn_opencl.c` 的 `handle_printf`）建的参数结构是紧排结构（`glsl_struct_type` 的 `packed` 为 true），本来就把每个字段的起点按 4 对齐，`arg_sizes` 取 `glsl_get_cl_size`。原来的预留量是紧排结构的 `glsl_get_cl_size` 按 4 对齐，即各参数尺寸之和按 4 对齐；现在按 `printf_args_size` 逐个参数累加并按 4 对齐。新值不小于旧值，只有连续出现不足 4 字节的参数时才更大：{char, int} 新旧都是 8，{char, char} 从 4 变成 8。新值与 `handle_printf` 实际写入的范围一致。
- 依据：上游 mesa 合并请求 43368（"nir, spirv: Printf related fixes" 的三个提交）与合并请求 43885（"nir, spirv: Widen boolean DebugPrintf arguments to 32-bit"）。参数起点 4 对齐："The u_printf consumer expects each argument to start at a 4-byte-aligned offset." [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/ef80cf0f1e57.patch:7-9]，预留量改用逐个参数对齐后的总长 [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/ef80cf0f1e57.patch:28-39]；三分量补成四分量："u_printf decodes vec3 arguments using a four-component stride." [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/db70cf645dc9.patch:7-8]，`nir_printf_fmt` 一侧的写法 [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/db70cf645dc9.patch:28]；布尔参数在参数结构里用布尔字段、写进缓冲时扩成 32 位整数 [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/2329baffd13c.patch:10-14]，`nir_lower_printf` 一侧的 `nir_b2i32` [参考: ext-src/fdo-mesa-printf-align-shuffle-intel/2329baffd13c.patch:32-35]；读取一方的规则见 `u_printf_impl` 的参数循环（`men_components`、`elmt_size` 与循环末尾的 `align_uintptr(buf_pos, 4)`）。长向量一支是本项目加的，上游的这四个提交只有普通参数一支；两支共用同一处偏移累加与布尔扩宽的位宽。

### 移植基线与差异

本模块是上游 mesa 合并请求 45181 在 26.0.8 上的移植。合并请求的 39 个提交里移植 37 个；intel 的两个提交不移植，改为 Mali 与 PanVK 的对应改动（Mali 优化循环接入循环合并、PanVK 报告长向量）。

前置三项不在合并请求里，按上游补齐：

- SPIR-V 头与文法取 mesa 主线的版本，含 `SpvCapabilityLongVectorEXT = 5425` 与 `SpvOpTypeVectorIdEXT = 5288`。
- Vulkan 头与 `vk.xml` 升到 1.4.337，这是含 `VK_EXT_shader_long_vector` 的最早版本。
- 常量处理按上游合并请求 45411 的第一个提交拆进 `vtn_constants.c`，入口是 `vtn_handle_constants`。`OpSpecConstantOp` 的处理没有拆成单独的 `vtn_handle_spec_constant_op`，仍在 `vtn_handle_constants` 里。

合并请求按 mesa 主线写成，与 26.0.8 的冲突按下面三种做法处理：

1. 上下文不同、意图相同：按 26.0.8 的现有代码写出合并请求这一块的意图。
2. 合并请求移动的已有代码引用了主线才有的 NIR 操作（例如 `nir_ffma_weak`、`nir_ftanh`、`nir_acos`）：不引入这些操作，保留 26.0.8 的写法（`fp_math_ctrl`、`nir_ffma`、`nir_uadd_carry`、`nir_usub_borrow`、`build_asin` 等）。主线的 VALVE 混合点积与张量类型不移植。
3. 合并请求的新代码用到主线才有的助手：按主线原样补进。`vtn_alu.c` 补 `vtn_collect_ssa_sources` 与 `vtn_downconvert_ssa_sources`；`nir.h` 补 `nir_src_use_instr` 与 `nir_block_num_preds`。26.0.8 的 `predecessors` 是集合，`nir_block_num_preds` 的函数体取 `predecessors.entries`。`nir_def_as_phi_or_null` 在 26.0.8 已由宏生成，不另补。

`nir_opt_loop_fuse.c` 里四处 `nir_alu_src_is_trivial_ssa` 的调用按 26.0.8 的函数签名改写，行为相同。

与上游行为一致或可接受的差异：

- 打开 `mediump_16bit_alu` 时（只有 `spirv_to_dxil` 打开），`load_const` 与 `f2fmp` 的次序可能与上游不同。
- 几何运算的操作数是 `mediump` 时，可能多出一组重复的 `f2fmp`。

### 限制

- 分量数上限是 1024：PanVK 报告规范规定的最小值，前端拒绝更长的向量。
- 不展开的长向量循环（34 个分量起）把中间数组降到 scratch，每个调用的线程局部存储随分量数增长；1024 个分量的测量值是 65536 字节。

## 着色器执行重排与不透明度微图的 SPIR-V 前端

SPIR-V 前端接受 `SPV_EXT_shader_invocation_reorder` 与 `SPV_EXT_opacity_micromap` 的全部指令、能力、存储类与执行模式，把命中对象交给驱动的降低处理。做法照光线查询：不透明值只作占位，前端不读也不写它。

- `OpTypeHitObjectEXT` 记成新的基础类型 `vtn_base_type_hit_object`，glsl 类型用 `uint64` 占位。命中对象变量的类型因此只在一处表达，前端不为它算布局。
- `HitObjectAttributeEXT` 存储类映射到 Private 模式（`nir_var_shader_temp`）：这类变量由 `OpHitObjectGetAttributesEXT` 写、由 `OpHitObjectRecordFromQueryEXT` 读、跨 `OpHitObjectExecuteShaderEXT` 存活，模块级私有变量具有这三条性质。
- 每条 `OpHitObject*EXT` 换成一条 `hit_object_*` 内建，第一个源是命中对象变量的 deref，其余源与 SPIR-V 操作数同序。`OpHitObjectTraceRayEXT` 的两个着色器表操作数合成一个 `uvec2`；`OpHitObjectRecordFromQueryEXT` 的命中种类操作数可选，缺省时补一个 undef，内建的形状固定。各 `OpHitObjectGet*EXT` 的返回类型按指令给出的类型分出向量、矩阵与数组，数组逐元素各开一条读取内建。
- `OpReorderThreadWithHintEXT`、`OpReorderThreadWithHitObjectEXT` 与 `OpHitObjectReorderExecuteShaderEXT` 换成一条重排内建（后者另留一条执行内建）。前端不删它，由驱动决定怎么处理。
- 能力：`ShaderInvocationReorderEXT`（5388）、`RayTracingOpacityMicromapEXT`（5381）与 `RayTracingOpacityMicromapExecutionModeKHR`（6032）都接受；执行模式 `OpacityMicromapIdKHR`（6031）接受但不写任何着色器信息——PanVK 的遍历常开微贴图分类，光线查询一侧用不到这个执行模式。光线标志 `RayFlagsForceOpacityMicromap2StateEXTMask`（`0x400`）按普通光线标志透传，由遍历读取。
- 新内建写进 `nir_intrinsics.py`，并补发散分析、`nir_print` 与调用内建的载荷标记需要的条目：`hit_object_trace_ray` 与 `hit_object_execute_shader` 是调用内建，优化器要按它们标载荷写入，否则会把调用前的载荷折叠掉。
- 单测：`src/compiler/spirv/tests/hit_object.cpp` 覆盖类型的解析、各内建的第一个源与操作数次序、可选操作数的补位，以及存储类到 Private 模式的映射。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 类型化资源的 64 位原子不另建 R64 视图，描述符仍按 `R32G32_UINT` 写 | 本驱动直接写 Mali 描述符，两种格式的硬件格式同为 `RG32UI`、步长同为 8 字节；着色器一侧由翻译库声明 `R64ui` | 照 vkd3d-proton 给资源的视图格式名单加 `R64_UINT` 别名：它的作用是提示驱动关掉压缩，本驱动不经 Vulkan 视图，存储用途已挡住 AFBC | [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:402-417] |
| `AtomicInt64OnTypedResource` 按 `image_int64_atomics` 与最高档不低于 6.6 回答，另设诊断位 | 与组共享、描述符堆两项同受运行时 6.6 校验串的约束；诊断位用于开发板上关掉这一项再查 | 仅看 Vulkan 特性回答：最高档低于 6.6 时运行时终止建设备 | 运行时的 6.6 校验串与核对次序见[运行时对能力的查询](../../../d3d12/loading/caps/platform.md#1005%20之后的着色器模型一致性核对)；[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9503-9506] |
| 顶点与域着色器里的子组运算改在计算上执行，与写内存一项共用选路 | 硬件顶点阶段有投机执行与两段拆分两个问题；本项目已为写内存一项建了同一条路，编译与绘制用同一个纯函数 | 报告顶点阶段、仍按 IDVS 编：投机执行的通道与两段的通道组成会被子组运算看到。维持不报告：D3D12 的 `WaveOps` 仍为真，顶点着色器里的波操作结果没有保证 | [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_physical_device.c:1061-1068] |
| 阶段位仅在几何链可用时加四个图形阶段 | 在计算上执行顶点阶段的路仅在几何链可用时存在 | 所有架构都报告：第 12、13 代与 `RK_VK_GS=0` 时没有这条路 | `panvk_has_geometry_shaders` |
| 几何链不可用时仍按硬件顶点阶段编译，写一行原因 | `WaveOps` 不能按阶段部分回答，拒绝建管线会让应用整体失败 | 拒绝建管线并写原因 | [推断] |
| 几何着色器的子组结果按原子返回值的做法转交，两类共用序号与上限 | 同一个问题（rast 段重算），已有做法，不另起机制；Vulkan CTS 子组测试的 framebuffer 变体在几何阶段把子组结果写进输出再读回 | 照 Honeykrisp 不转交：rast 段里由子组得出的输出值可能与主 GS 不同 | [参考: ext-src/mesa-main/src/asahi/vulkan/hk_physical_device.c:845-846] |
| count 段不转交 | count 段与主 GS 的调用到通道的映射相同，结果相同 | 从 count 段向主 GS 再转交一次：多一块转交区与一组写 | `poly_nir_lower_gs.c` 的说明 |
| `subgroupSupportedStages` 进编译环境，随之进两个 UUID、缓存键与导出的二进制 | 阶段位随架构与 `RK_VK_GS` 变化，在上报 UUID 之前就已确定，并改变编译结果与绘制选路 | 只进缓存键：交换着色器二进制的进程报同一个 `shaderBinaryUUID`，读回的着色器与报告的阶段位不符 | `panvk_shader_compile_env.h`、`panvk_hash_state` |
| 纹理与图像结果的 16 位折叠照 ir3 接入 `nir_opt_16bit_tex_image`，仅折浮点结果，舍入方式取未定 | 整数截断与硬件转换的舍入方式没有资料可查，只折叠不依赖这两点的情形 | 照 ir3 同时折整数结果并取 RTZ：硬件行为无依据 | [参考: ext-src/mesa-main/src/freedreno/ir3/ir3_nir.c:1782-1792] |
| FP16 不设指令数门槛，仅记录读数 | 判据是正确性与已有语料的统计不变差；"减少多少条"没有出处 | 设百分比门槛 | 本模块的选择 |
| 16 位 varying 的槽由片元着色器选出，顶点着色器按片元着色器的输入表写；仅在同一批里恰有这两段时降 | 一个槽的位宽两段必须相同；两段的 mediump 标记可以不同，例如顶点着色器写 `min16float`、像素着色器按 `float` 读（语料 `fp16_ps_float`） | 照上游 `pan_nir_lower_mediump_io` 各段按本段的标记各自降：标记不同时一段按 16 位写、另一段按 32 位读 | [参考: ext-src/mesa-main/src/panfrost/compiler/pan_compiler.c:474-520] |
| 硬件变体与软件变体按同一组槽降 | 内部几何着色器按硬件变体的输出表把软件变体写的这些槽按 16 位移动到硬件 varying | 照上游只降硬件变体：rast 段按 16 位收窄时取到 32 位浮点的低半字 | [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:1612-1614] |
| 平直插值与当纹理坐标用的槽保持 32 位，保留 `bi_fp32_varying_mask` | 后端不支持 16 位的平直 varying；纹理坐标保持 32 位，采样可以合并成 `VAR_TEX`，硬件也不支持 16 位纹理坐标（该函数前的说明） | 照上游删去这个掩码，这两类槽也降 | `bi_fp32_varying_mask` 的说明 |
| 按 noperspective 插值读的槽保持 32 位 | 顶点着色器写出前把值乘以 w，16 位时乘积超过 65504 溢出成无穷大；`min16float` 的原值在范围内，结果却成了无穷大 | 照上游不排除这类槽 | `pan_nir_lower_noperspective_vs`；[参考: ext-src/mesa-main/src/panfrost/compiler/pan_compiler.c:387-428] |
| 批里有外壳、域或几何着色器时不降，rast 段与域着色器的输出不降 | 这时片元着色器读的是域着色器或 rast 段写的值，这两段与片元着色器之间没有同批选槽的交接 | 照上游对 rast 段按本段标记降：与片元着色器的读法无约定，标记不同时错配 | [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:1674-1677] |
| D3D12 按段缓存在两段都命中后判配对，不相容时重编 | 键不变，相容的组合仍命中；只有位宽或 noperspective 掩码不同的一对重编 | 把对方段的签名表并进键：同一个顶点着色器配不同像素着色器时不再命中 | [着色器缓存的设计](../../../d3d12/cache/shader-cache/design.md#两段的配对) |
| 长向量在前端降成数组与逐分量循环，不加 NIR 指令 | 绝大多数运算按分量进行，按标量写法包一个循环即可；后端只看到普通的数组、循环与逐分量运算 | 给 NIR 加任意长度的向量 | 上游合并请求 45181 的描述 [参考: ext-src/fdo-mesa-mr45181-long-vector/mr45181.json] |
| 按上游合并请求的提交逐个移植，去掉 intel 的两个提交 | 结构与上游一致，上游合入后可以逐个提交对照；本项目不编 intel 驱动 | 只取最终差异一次写入；连同 intel 文件一起移植 | [参考: ext-src/mesa-mr45181/SOURCE.md] |
| 只补三项前置，不同步整个 `src/compiler/spirv/` | 主线的 SPIR-V 目录依赖 `nir.h` 约 960 行的新接口，整目录同步会改动 Vulkan、D3D12、OpenCL 与预编译内核的全部 SPIR-V 路径 | 整目录换成主线 | 本模块的选择 |
| 冲突时保留 26.0.8 的 NIR 操作，主线新加的助手按原样补进 | 主线的新 NIR 操作牵动后端与常量折叠；助手是合并请求新代码的直接依赖，原样补进便于以后对齐 | 引入主线的 NIR 操作；为助手另写等价实现 | 本模块的选择 |
| Vulkan 头升到 1.4.337 | 含 `VK_EXT_shader_long_vector` 的最早版本，比原有的 335 只新两档 | 升到主线的 368；只抄入一个扩展的结构 | [参考: ext-src/vulkan-docs/ChangeLog.adoc:1372] |
| `native_vector_sizes_mask` 取 0 | Mali 的向量化上限是 4 个分量，8 或 16 分量的 NIR 向量在后端仍要拆开 | 把 8、16 设为原生长度 | 上游 anv 的取值 [参考: ext-src/fdo-mesa-mr45181-long-vector/mr45181.diff] |
| `bi_optimize_loop_nir` 在 `nir_lower_vars_to_ssa` 之后调 `nir_opt_loop_fuse` | 与 intel 的 `brw_nir_optimize` 同一位置，两边的循环结构相同 | 放在优化循环之外只调一次 | 上游 intel 的对应提交 [参考: ext-src/mesa-mr45181/SOURCE.md] |
| 数组下标降低的阈值 256 与展开上限 32 不改 | 没有参考说明长向量应取其它值；33 个分量以内已全部展开 | 为长向量调大阈值或上限 | 本模块的测量 |
| PanVK 在所有架构无条件报告长向量，`maxVectorComponents = 1024` | 长向量全部在前端处理，与 GPU 代际无关；1024 是规范规定的最小值 | 按架构报告；报告更大的上限 | 上游 anv 无条件报告；[参考: ext-src/vulkan-docs/chapters/limits.adoc:7498] |
| `panvk_get_spirv_options` 的 `max_vector_components` 取物理设备的属性 | 上限随物理设备的报告变化，前端与应用看到的是同一个值 | 在 `panvk_spirv_options_base` 里写常量 | 上游 anv 的 `anv_shader_get_spirv_options` |
| 前端认识 `LongVectorEXT`，不等驱动报告 | 能力的关在 `implemented_capabilities` 与 1024 的检查；Vulkan 应用与 D3D12 只在驱动报告、内部设备启用之后才交来长向量码流 | 只在驱动报告之后才把能力加入 `implemented_capabilities` | 本模块的选择 |
| 长向量常量每个 SPIR-V 块物化一次 | 跨块复用物化的数组时，不支配的块会读到没有写入的数组 | 整个函数只物化一次 | 上游合并请求的做法 [参考: ext-src/fdo-mesa-mr45181-long-vector/mr45181.diff] |
| 增加单测与 D3D12、`vkcompute` 两处的接入 | 上游合并请求没有单测；D3D12 的 6.9 与开发板验证需要它们 | 只移植上游的代码 | 本模块的选择 |

## 与上游不同之处

| 不同之处 | 理由 |
|---|---|
| PanVK 在第 10 代报告顶点、外壳、域、几何的子组阶段，上游仅报告片元与计算 | 本项目有在计算上执行这些阶段的路（有副作用的顶点阶段与几何链），上游的 PanVK 没有 |
| 几何着色器子组结果的转交 | 上游 poly 没有；rast 段重算的结果与主 GS 不同 |
| FP16 仅接入 `nir_opt_16bit_tex_image`，不移植带 `is_kraid` 条件的规则与 `nir_lower_mediump_vars` | 上游这些改进仅在新后端 Kraid 上打开，注释写明旧后端上可能变慢 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:503-512] |
| 类型化资源的 64 位原子不加 R64 视图别名，vkd3d-proton 加格式名单 | 本驱动直接写 Mali 描述符（见设计选择第一行） |
| 16 位 varying 由片元着色器选槽、顶点着色器按同一组槽写，上游各段按本段的 mediump 标记各自降 | 两段的标记可以不同；D3D12 的两段在同一批里编译，可以交接 |
| 软件顶点着色器与硬件变体同降，上游软件变体不降 | 本驱动的内部几何着色器按硬件变体的表移动 16 位槽 |
| 平直、纹理坐标与 noperspective 的槽保持 32 位，上游只看 mediump 标记 | 理由见设计选择中这两行 |
| rast 段不降，上游降 | 本驱动只在顶点着色器与片元着色器同批时约定槽 |
