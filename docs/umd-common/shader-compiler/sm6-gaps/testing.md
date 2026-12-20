# 着色器模型 6.x 编译缺口的测试

本文件写四项的单测覆盖、探针六项的判据、FP16 的读数、长向量代码规模的测量与上板时要核对的项。做法见 [design.md](design.md)，字段、日志行、选项与失败信息见 [reference.md](reference.md)。

- 文档号：`UMC-CC-SM6`。

## 电脑上的检查

单测都在 x64 构建目录上运行，不建真实设备；D3D12 的编译单测用假 kmod 设备上的 PanVK 编出真的 Mali 二进制。

| 单测 | 可执行文件或套件 | 覆盖的内容 |
|---|---|---|
| D3D12 计算的真后端编译 | `d3d12_shader_compile_test.exe` | 类型化资源 64 位原子的五份语料（`sm66_typed_i64_tex2d`、`_tex2darray`、`_tex3d`、`_buf`、`_cmpxchg`，`cs_6_6`，资源格式 `R32G32_UINT`）：SPIR-V 声明 `Int64ImageEXT`（5016），有一个格式为 `R64ui`（40）的 `OpTypeImage`，编成非空的 Mali 二进制；内部设备的 `shaderImageInt64Atomics` 临时置假时 `sm66_typed_i64_tex2d` 被拒绝、返回 `VK_ERROR_FEATURE_NOT_PRESENT`，恢复后同一码流编出 |
| D3D12 图形的真后端编译 | `d3d12_gfx_shader_compile_test.exe` | 波操作的五份语料（`sm60_wave_vs`、`sm60_wave_vs_uav`、`sm60_wave_hs`、`sm60_wave_ds`、`sm60_wave_gs`）按内部设备的能力翻译并编出非空二进制：顶点两份与域一份 `uses_lane_ops` 为真并带软件变体，不带波操作的对照着色器为假；几何一份的主 GS 每次调用转交 1 个字，直通对照转交 0 个字、主 GS 为空；按 `RK_VK_GS=0` 的报告造的设备上 `sm60_wave_vs` 仍编出、`uses_lane_ops` 为假，降级行全文仅写一次，第二次仅写计数。16 位运算的六份语料（`fp16_vs_min16`、`fp16_ps_min16`、`fp16_vs_half`、`fp16_ps_half`、`fp16_cs_packed`、`fp16_ps_image`）的 SPIR-V 声明 `Float16`，各段编出非空二进制，每个变体打印 XXH64。16 位 varying：`fp16_vs_min16` 配 `fp16_ps_min16` 时 `COLOR0`（`VAR1`）两段都是 16 位、内部几何着色器的 16 位槽掩码只含这个槽，配 `fp16_ps_float` 时两段都是 32 位，两次编出的顶点二进制不同；两个顶点着色器交叉配对时着色器缓存的判定两个方向都是 `SLOT_WIDTH`（`slot VAR1 vertex 16-bit pixel 32-bit` 与 `vertex 32-bit pixel 16-bit`）；不带像素段单独编译时输出表没有 16 位槽，硬件与软件变体的散列等于配 `fp16_ps_float` 时的那两份；批里有几何段 `fp16_gs_min16` 时两段都没有 16 位槽，顶点着色器各变体与配哪种像素段无关；`fp16_vs_min16_uv` 配 `fp16_ps_min16_uv` 时仅 `COLOR0` 为 16 位，当采样坐标的 `TEXCOORD0` 与按 noperspective 读的 `COLOR1` 保持 32 位 |
| 1004 的回答 | `d3d12_caps_test.exe` | 开发板实测的 `DataSize=64` 按原样输入：`AtomicInt64OnTypedResource` 在 6.8 为真、回答行写 `=TRUE`、没有原因行；表值的 `shaderImageInt64Atomics` 置假时 6.8 也为假，写一行"GPU 不支持"的原因，查两次仍一行，强制置真也为假；强制置假与强制置真（截到 6.5）各写一行 |
| 判定与表值 | `d3d12_sm_rules_test.exe` | `d3d12_sm_answer_typed_int64`：6.8 与 6.6 为真、6.5 为假，GPU 不支持时为假（强制置真也不能置真），强制置假与假优先；三个诊断位互不重叠，`all` 是三位之和；子组阶段的表值架构 10 是 `0x3f`、12 与 13 是 `0x30`，去掉四个图形阶段时判定不变 |
| 内部设备的能力 | `d3d12_panvk_device_test.exe` | 假 kmod 设备（架构 10）上 `subgroup_supported_stages` 是 `0x3f`、`shader_image_int64_atomics` 为真，换成的判定输入与架构 10 的表值逐字段相等；四个图形阶段位与 Vulkan 的取值由编译期断言核对 |
| 子组一项的判断与选路 | `meson test --suite panvk` 的 `panvk_vs_sidefx` | 子组一项的四种组合；与写内存一项合成的十六种组合，编译时的软件变体与绘制时的直通几何着色器跟着同一个结果；手工构造的 NIR：`reduce`、`ballot`、`read_first_invocation`、`load_subgroup_invocation`、`load_subgroup_eq_mask` 与系统值变量形态的通道号为真，`load_subgroup_size`、系统值变量形态的子组大小与没有子组运算为假；`subgroupAdd(gl_VertexIndex)` 的 SPIR-V 在降系统值前后都为真，已有八个真实输入为假 |
| 几何着色器的转交 | `meson test --suite panvk` 的 `panvk_nir_lower_poly` | `subgroupAdd(gl_PrimitiveIDIn)`：每次调用 1 个字，主 GS 写一次，rast 段没有 `reduce`、读回一次；循环里的 `subgroupBallot`：字数 1 + 4 × 32 = 129，循环里序号每转一次加 4，rast 段有"序号加 4 不超过 129"的判断，count 段保留 `read_first_invocation` 且没有转交写；原子与子组混合共用序号，每次调用 4 + 1 = 5 个字、五次写的地址互不相同；合计 1057 个字时截到 1024 |
| 16 位 varying 的选槽 | `meson test --suite panvk` 的 `panvk_nir_lower_poly` | `test_mediump_vary16` 手工构造六个槽：两段都是 mediump 平滑插值的 `VAR0` 降到 16 位；当纹理坐标的 `VAR1`、平直插值的 `VAR2`、片元一侧有 highp 读的 `VAR3`、顶点一侧 highp 写的 `VAR4`、按 noperspective 读的 `VAR5` 保持 32 位。降过的读写不再带 mediump 标记；两段每个一般槽位宽相同；内部几何着色器按顶点着色器的表取到的 16 位槽只有 `VAR0`，rast 段这个槽写 8 字节；带流输出的顶点着色器没有候选；没有候选时片元着色器不变 |
| 着色器缓存键 | `meson test --suite panvk` 的 `panvk_shader_cache_key` | `subgroupSupportedStages` 取 `0x3f` 与 `0x30` 时键不同，同一取值两次键相同；`0x3f`、`0x30`、`0xbf` 原样落在编译环境的阶段位字节上 |
| 两个 UUID 与导出的二进制 | `meson test --suite panvk` 的 `panvk_shader_binary_env` | `subgroupSupportedStages` 不同时 UUID 的散列不同；设备的阶段位换成另一种取值时，原样的二进制读回返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT`，原因行的字节名是 `subgroupSupportedStages` |
| `--device-info` | `meson test --suite panvk` 的 `panvk_spv_to_pnir` | 有 `feature shaderImageInt64Atomics 1`、`feature storageInputOutput16 1`；`property subgroupSupportedStages` 随 `RK_VK_GS` 是 63 或 48 |
| 16 位折叠 | `meson test --suite panfrost` 的 `bifrost_16bit_tex_image` | 十个用例反汇编核对：第 10 代上只转成 16 位浮点的采样结果取 `TEX_SINGLE .16`、图像读取 `LD_TEX .f16`、16 位写数据取 `ST_CVT .f16` 或 `.u16`；结果另有 32 位用途、第 9 代、着色器规定了 RTE 或 RTZ、显式 `f2f16_rtz`、整数结果转 16 位五种情形不折叠 |

通过时的末行：

| 单测 | 末行 |
|---|---|
| `d3d12_shader_compile_test.exe`、`d3d12_gfx_shader_compile_test.exe`、`d3d12_panvk_device_test.exe` | `RESULT PASS` |
| `d3d12_caps_test.exe` | `d3d12_caps_test: PASS (0 checks failed)` |
| `d3d12_sm_rules_test.exe` | `d3d12_sm_rules_test: PASS (0 checks failed)` |
| `panvk_vs_sidefx`、`panvk_nir_lower_poly` | `RESULT pass (0 failure(s))` |
| `bifrost_16bit_tex_image` | `bifrost_16bit_tex_image: all checks passed` |

类型化资源 64 位原子五份语料的反汇编（`pan_nir_replay --disasm`）：

| 语料 | 原子指令 | 地址指令 | 二进制 |
|---|---|---|---|
| `sm66_typed_i64_tex2d`、`_tex2darray`、`_tex3d` | 各 4 条 `ATOM_RETURN.i64` | 各 4 条 `LEA_TEX` | 各 768 字节 |
| `sm66_typed_i64_buf` | 4 条 `ATOM_RETURN.i64` | 4 条 `LEA_BUF` | 896 字节 |
| `sm66_typed_i64_cmpxchg` | 1 条 `ATOM_RETURN.i64.compare.axchg` | `LEA_TEX` | 256 字节 |

## 探针六项

`d3d12probe.exe -sm6` 里与本模块有关的六项。输入、期望值与输出行见[探针：12_x](../../../d3d12/testing/probe-12x/README.md)。

| 子测试 | 前提 | 判据 |
|---|---|---|
| `sm66_typed_i64_tex` | 6.6，`AtomicInt64OnTypedResourceSupported` | 4x4 `R32G32_UINT` 纹理上四种 64 位原子的 16 个终值与期望表逐值相同；0 行的加法向高 32 位进位 |
| `sm66_typed_i64_buf` | 同上 | `R32G32_UINT` 类型化缓冲上同样的运算，终值与上一项相同 |
| `sm66_typed_i64_cmpxchg` | 同上 | 偶数线程交换成功、奇数线程失败，16 个纹素终值与 16 个返回的原值逐值相同 |
| `sm60_wave_vs` | 6.0，`WaveOps` | 位置、varying 与 UAV 三处的值相同；按 `f` 分组后组内 `c` 相同且等于组的大小，`p` 恰为 `0..c-1`，`s` 等于组内 `v` 之和，组内恰有一个 `p` 为 0 的调用、它的 `v` 等于 `f` |
| `sm60_wave_ds` | 同上 | 同上，在域着色器里 |
| `sm60_wave_gs` | 同上 | 同上，在几何着色器里 |

波操作三项的最后一条判据不要求 `f` 是组内最小的 `v`：`WaveReadLaneFirst` 取下标最小的活动通道，通道下标与 `v` 的大小次序无关 [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:191-194]。判据不含固定数值，与一个波里有哪些调用无关。

## FP16 的读数

读数取法见 [reference.md](reference.md) 的"统计脚本"。读数只记录，不设门槛；判据是正确性与已有语料的统计不变差（指令数与寄存器数不增加）。

| 读数 | 份数 | `cvt_f32_to_f16` | 片元指令合计 | 说明 |
|---|---|---|---|---|
| 起点（加 16 位语料之后） | 101 | 50 | 4462 | 计算 46 份、片元 23 份、顶点 32 份 |
| 纹理与图像结果的 16 位折叠之前 | 117 | 52 | 4610 | 计算 49 份、片元 24 份、顶点 44 份；比起点多了波操作等语料 |
| 纹理与图像结果的 16 位折叠之后 | 117 | 48 | 4606 | 仅两份片元着色器变化，见下表；寄存器数不变，其余 115 份二进制散列不变；`pan_nir_replay` 117 份全部 `match` |
| 顶点输出的 16 位 varying 之后 | 130 | 62 | 5252 | 计算 49 份、片元 28 份、顶点 53 份。比上一行多 13 份：已有语料变化的 3 份见下表，另 10 份来自新增的着色器缓存配对与 16 位 varying 语料；上一行的 117 份散列仍都编出；`pan_nir_replay` 130 份全部 `match` |

16 位折叠前后变化的着色器：

| 语料 | 折叠前 | 折叠后 | 寄存器 |
|---|---|---|---|
| `fp16_ps_image` | 166 条 | 164 条 | 23，不变 |
| `fp16_ps_min16` 与 `fp16_ps_half`（两份语料编出同一个二进制） | 167 条 | 165 条 | 23，不变 |

顶点输出的 16 位 varying 前后变化的着色器（`fp16_vs_min16` 与 `fp16_vs_half` 编出同一份顶点着色器，`fp16_ps_min16` 与 `fp16_ps_half` 编出同一份片元着色器）：

| 着色器 | 之前 | 之后 |
|---|---|---|
| 顶点着色器硬件变体的 varying 段 | 21 条、12 个寄存器 | 18 条、9 个寄存器；位置段 18 条、8 个寄存器，不变 |
| 顶点着色器软件变体 | 148 条、16 个寄存器 | 151 条、18 个寄存器：多 3 条 `U16_TO_U32`（写 poly 缓冲之前的零扩展）与 1 条 `MOV.i32`，少 1 条 `F16_TO_F32` |
| 片元着色器 | 165 条、23 个寄存器 | 165 条、23 个寄存器；一条 `LD_VAR_BUF_IMM.f16` 的源格式由 `src_f32` 变为 `src_f16` |

## 长向量的单元测试

| 单测组 | 可执行文件 | 套件 | 用例数 |
|---|---|---|---|
| `LongVector` | `spirv_tests.exe`（`src/compiler/spirv/tests/long_vector.cpp`） | `spirv` | 42 |
| `nir_opt_loop_fuse_test` | `nir_tests.exe`（`src/compiler/nir/tests/opt_loop_fuse_tests.cpp`） | `nir` | 6 |
| 离线编译的长向量用例 | `panvk_spv_to_pnir_test.exe`（`src/panfrost/vulkan/tests/panvk_spv_to_pnir_test.c`） | `panvk` | 加在已有的 `panvk_spv_to_pnir` 测试里 |

命令（`<构建目录>` 是 mesa 的构建目录）：

```
meson test -C <构建目录> --suite spirv
```

```
meson test -C <构建目录> --suite nir
```

```
meson test -C <构建目录> --suite panvk
```

结果：`spirv_tests.exe` 末行 `[  PASSED  ] 67 tests.`；`nir_tests.exe` 末行 `[  PASSED  ] 5909 tests.`，其后一行 `  YOU HAVE 9 DISABLED TESTS`；三个套件都没有失败项。

### `LongVector`

码流是注释里的 SPIR-V 汇编经 `spirv-to-c-array.py` 生成的字数组，汇编与校验都用 `--target-env vulkan1.3`。测试的选项在 `capabilities` 里打开 `LongVectorEXT`，`max_vector_components = 1024`。数值用例先依次运行 `nir_lower_vars_to_ssa`、`nir_opt_loop_unroll`、`nir_opt_constant_folding`、`nir_copy_prop` 与 `nir_opt_dce` 直到不再变化，再把写回缓冲的存储指令的常量值与期望逐个比较；期望由公式计算。

| 方面 | 用例 | 覆盖的内容 |
|---|---|---|
| 类型与能力 | `vec1_is_scalar`、`vec4_unchanged`、`vec1025_exceeds_max`、`vec8_without_capability`、`vector_id_ext_values` | 1 个分量按标量处理；4 分量向量与改动前相同、不建循环；1025 个分量写出 `exceeds the target maximum`；未声明能力时 8 分量向量写出 `Invalid component count for vector type`；`OpTypeVectorIdEXT` 取常量分量数 |
| 逐分量 ALU | `vec8_fmul_fadd_values`、`vec8_fmul_fadd_loops`、`vec5_shl_xor_values`、`f16_vec16_fmul_values`、`iadd_carry_values`、`select_values`、`bitcast_values` | 浮点与整数的逐分量运算的取值；降低后的循环个数；16 位浮点的 16 分量乘法；多结果 ALU；`OpSelect`；`OpBitcast` 按分量重组 |
| 常量 | `const_composite_cached_in_block`、`const_composite_per_block`、`const_null_values`、`spec_constant_composite_values` | 同一块里只物化一次；不同块各物化一次；空常量；特化常量的组合 |
| 组合操作 | `composite_construct_scalars`、`composite_construct_vec4s`、`composite_construct_vec1`、`composite_extract`、`vector_extract_dynamic`、`vector_shuffle_reverse` | 由标量、4 分量向量与 1 分量向量构造；提取；动态下标；反序的 `OpVectorShuffle` |
| GLSL.std.450 | `glsl450_fmix`、`glsl450_fabs`、`glsl450_modf_struct`、`glsl450_frexp`、`glsl450_length` | 逐分量的扩展指令；返回结构的 `ModfStruct`；`Frexp`；`Length` 用归约求点积 |
| 归约 | `dot_values`、`all_any_values` | `OpDot`；`OpAll` 与 `OpAny` |
| 子组与函数 | `subgroup_fadd_reduce_loop`、`subgroup_broadcast_first_loop`、`function_call_values` | 子组 `FAdd` 归约与 `BroadcastFirst` 按分量循环；长向量作为函数参数与返回值 |
| Intel 子组移位 | `subgroup_shuffle_up_intel_loop`、`subgroup_shuffle_down_intel_loop`、`subgroup_shuffle_up_intel_array_src1`、`subgroup_shuffle_up_intel_vec4_lowered` | 见下文 |
| printf 与访问限定 | `debug_printf_vec8`、`volatile_store_access` | 长向量参数的 `DebugPrintf`；写回带 `Volatile` 的目的地时，拆出的每条写入都带 `volatile` |
| printf 的参数布局 | `debug_printf_u8vec8_then_scalar`、`debug_printf_u16vec5_then_scalar`、`debug_printf_uvec3_padded`、`debug_printf_bool_widened` | 见下表 |

Intel 子组移位的四个用例（码流声明 `SubgroupShuffleINTEL` 与 `SPV_INTEL_subgroups`，与其它用例一样按 `--target-env vulkan1.3` 汇编与校验）：

| 用例 | 输入 | 期望 |
|---|---|---|
| `subgroup_shuffle_up_intel_loop` | 八分量 32 位无符号长向量做 `OpSubgroupShuffleUpINTEL`，移位量为常量 1 | `spirv_to_nir` 成功；入口函数顶层恰一个循环，循环内恰一条 `shuffle_up_intel`；结果与两个值源都是 1 分量 32 位，第 2 号源是常量 1；没有第二条新指令，也没有 `shuffle`；最宽的值不超过 4 分量 |
| `subgroup_shuffle_down_intel_loop` | 同上，`OpSubgroupShuffleDownINTEL` | 同上，指令为 `shuffle_down_intel` |
| `subgroup_shuffle_up_intel_array_src1` | `OpSubgroupShuffleUpINTEL` 的第一个值操作数是八分量 32 位无符号长向量，第二个是带 `ArrayStride 4` 的八元素 `uint` 数组（`OpTypeArray`），移位量为常量 1；码流通过 `spirv-val --target-env vulkan1.3`（退出码 0） | `spirv_to_nir` 失败（返回空），错误信息含 `Long-vector subgroup ops currently require all vector operands to be long vectors`。实测输出的失败位置在 `vtn_subgroup.c` 的 `vtn_build_subgroup_instr`，即长向量一支的第一条 `vtn_fail` |
| `subgroup_shuffle_up_intel_vec4_lowered` | 四分量 32 位无符号向量做 `OpSubgroupShuffleUpINTEL`，移位量为常量 1 | 没有循环，恰一条 4 分量的 `shuffle_up_intel`；按 Bifrost 的选项（`lower_shuffle`、`lower_to_scalar` 等，子组大小 16）运行 `nir_lower_subgroups` 之后有进展，NIR 里没有 `shuffle_up_intel`、`shuffle_down_intel` 与 `shuffle` |

`subgroup_shuffle_up_intel_vec4_lowered` 的选项里没有设过滤回调（`filter`），所有 `shuffle` 都降低，相当于架构号小于 9（Bifrost）时的行为；架构号不小于 9（Valhall）时，`bifrost_compile.c` 的 `bi_lower_subgroups_filter` 放过的 `shuffle` 不降低，这一情形本用例不覆盖（见[设计](design.md#intel-子组移位)）。

`subgroup_shuffle_up_intel_array_src1` 说明长向量一支的第一条 `vtn_fail` 有实际可达的输入：长向量在 NIR 里的类型是 `glsl_array_type(元素类型, 分量数, 步长)`，带 `ArrayStride` 的同长同元素数组得到同一个 glsl 类型，类型相等的 `vtn_assert` 因此放过。

printf 参数布局的四个用例在 `nir_lower_printf`（`max_buffer_size = 1024`）与化简之后，读出写进 printf 缓冲的每条写入在记录内的偏移、位宽与常量值，以及计数器上的预留量。偏移相对参数区起点（记录起点加 4）。期望由脚本按"每个参数起点 4 字节对齐、数组元素紧排、三分量按四分量预留、布尔按 32 位"计算，与[设计](design.md#debugprintf-的参数布局)中 `u_printf_impl` 的读法一致。

| 用例 | 参数（格式字符串） | `arg_sizes` | 参数区内的偏移 | 预留量 |
|---|---|---|---|---|
| `debug_printf_u8vec8_then_scalar` | 八分量 8 位长向量、32 位标量（`%v8hhu %u`） | {8, 4} | 元素 0～7，标量 8 | 16 |
| `debug_printf_u16vec5_then_scalar` | 五分量 16 位长向量、32 位标量（`%v5hu %u`） | {10, 4} | 元素 0、2、4、6、8，标量 12 | 20 |
| `debug_printf_uvec3_padded` | 三分量 32 位向量（`%v3u`） | {16} | 三个分量一次写在 0 | 20 |
| `debug_printf_bool_widened` | 布尔标量 `true`、32 位标量（`%u %u`） | {4, 4} | 布尔扩成 32 位的 1 在 0，标量 4 | 12 |

### `nir_opt_loop_fuse_test`

用 `nir_builder` 直接造出 `for (i = 0; i < limit; i++)` 形式的循环，循环体对函数临时数组读写。

| 用例 | 输入 | 期望 |
|---|---|---|
| `same_limit_same_element_fused` | 两个次数为 8 的循环，第二个读第一个写的同一项 | 合并成一个循环，两条写入都留在合并后的循环里 |
| `different_limit_not_fused` | 次数一个为 8、一个为 5 | 不合并 |
| `next_element_not_fused` | 第二个循环读第 `i + 1` 项 | 不合并 |
| `read_between_loops_not_fused` | 两个循环之间有一条读 `tmp[0]` 的指令 | 不合并：这条读不能移到第一个循环之前 |
| `single_loop_unchanged` | 只有一个循环 | 返回假，NIR 不变 |
| `barrier_in_body_not_fused` | 第一个循环体里有工作组 barrier | 不合并 |

### 离线编译的长向量用例

`panvk_spv_to_pnir_test` 在假 kmod 设备（GPU 号 `0xa8670005`，架构 10）上运行离线编译工具。三份码流的汇编源在 `src/panfrost/vulkan/tests/long_vector/`，字数组在 `panvk_long_vector_spv.h`；测试先按字节数、CRC-32 与 `OpTypeVector` 的分量数核对字数组。

- `--device-info` 的输出有一行 `extension VK_EXT_shader_long_vector`。
- `lv8`（8 个分量）与 `lv1024`（1024 个分量）退出码 0，清单两行，二进制非空；标准错误没有 `Unsupported SPIR-V capability`。物理设备的 `longVector` 没有交到前端时这一条不通过。
- `lv1025`（1025 个分量）退出码 1，标准输出没有清单行，标准错误含 `Vector component count 1025 exceeds the target maximum 1024` 与 `lv1025.note spirv to nir failed: spv=`。

D3D12 一侧的长向量编译（`sm69_long_vector8` 在真后端上编成 Mali 二进制）见[着色器模型 6.9 的测试](../../../d3d12/sm6/sm69/testing.md)。

## 长向量的代码规模

架构 10（GPU 号 `0xa8670005`），离线编译工具 `panvk_spv_to_pnir`。着色器从存储缓冲读一个 N 分量的 `float` 长向量，逐分量计算 `x * 2 + 1`，写回存储缓冲。二进制字节数取工具的清单；循环个数取后端 NIR 里的循环个数；scratch 取 `pan_shader_info.tls_size`。

| 分量数 | 二进制（字节） | 循环个数 | scratch（字节） |
|---|---|---|---|
| 5 | 256 | 0 | 0 |
| 8 | 384 | 0 | 0 |
| 16 | 640 | 0 | 0 |
| 32 | 1152 | 0 | 0 |
| 33 | 1152 | 0 | 0 |
| 34 | 2304 | 2 | 2176 |
| 64 | 3968 | 2 | 4096 |
| 1024 | 105856 | 2 | 65536 |

- 33 个分量以内全部展开；34 个分量起保留循环，函数临时数组降到 scratch。原因见 [design.md](design.md) 的"数组下标的降低次序与阈值"。
- 64 与 1024 个分量的两个循环没有合并：两个循环之间有常量数组初始化的写入 [推断]。

## 开发板上的检查

全部离屏，没有可见画面。

1. 运行 `d3d12probe.exe -sm6`：`sm66_typed_i64_tex`、`sm66_typed_i64_buf`、`sm66_typed_i64_cmpxchg`、`sm60_wave_vs`、`sm60_wave_ds`、`sm60_wave_gs` 六项 `PASS`；已有各项结果不变；末行 `fail=0`。
2. 核对同一次运行的驱动日志：1004 的回答行含 `AtomicInt64OnTypedResource=TRUE`；建设备没有以 `0x887A0020` 失败。
3. 核对同一次运行的驱动日志：没有 `uses subgroup operations whose result depends on the lane layout` 一行（几何开关缺省打开）。
4. 运行 `panvk_spv_to_pnir --device-info`（或 `vulkaninfo`）：`subgroupSupportedStages` 是 `0x3f`，`shaderImageInt64Atomics` 是 1。
5. 运行 `d3d12probe.exe -gfx`、`-gsh`、`-gts`、`-pso`：末行与上一个驱动包相同。
6. 运行 `vkgfx.exe` 缺省一轮：末行与上一个驱动包相同，测试 7（`io16poly`，16 位输出与输入）`PASS`。
7. 运行 `d3d12probe.exe -sm6` 的 `sm6_fp16`、`d3d12probe.exe -gfx` 与 `-pso`，后两项各运行两次（第二次可从运行时缓存命中）：结果与上一个驱动包相同；同几次运行的驱动日志里，同一对着色器反复建管线状态时没有配对不符的原因行（原因行原文见[着色器缓存的参考](../../../d3d12/cache/shader-cache/reference.md)）。
8. 运行 `vkcompute.exe -longvec`：`longvec5_u32`、`longvec8_f32`、`longvec1024_f32` 三项为 `PASS`，末行 `RESULT pass=6 fail=0 skip=0 exit=0`。三项的输入、公式与 `SKIP` 的原因行见[计算的测试](../../../vulkan/commands/compute/testing.md)的"开发板测试"一节。
9. 同一次运行在建设备前写出的 `longvec:` 一行为 `VK_EXT_shader_long_vector=1 longVector=1 maxVectorComponents=1024`。
10. 运行 `vkcompute.exe`（不带参数）：末行与上一个驱动包相同。SPIR-V 前端与 Mali 优化循环都有改动，这一组覆盖已有的计算路径。
11. 运行 `clprobe` 的缺省一轮：末行 `RESULT pass=<n> fail=<n> exit=<n>` 与上一个驱动包相同。SPIR-V 前端的 OpenCL 路径有改动。

长向量在 D3D12 一侧的判据（`d3d12probe -sm6` 的 `sm69_long_vector8` 与 1012 的日志行）见[着色器模型 6.9 的测试](../../../d3d12/sm6/sm69/testing.md)。

以下开发板事实未确认：

| 事实 | 现状 | 依据 |
|---|---|---|
| 开发板上 PanVK 报告的 `subgroupSupportedStages` 与 `shaderImageInt64Atomics` | 未确认 | 假 kmod 设备（架构 10）上为 `0x3f` 与 1；取值仅由架构号与 `RK_VK_GS` 决定 [推断] |
| 开发板上 1004 的 `AtomicInt64OnTypedResource=TRUE`，建设备成功 | 未确认 | 单测按开发板实测的 GPU 号 `0xa8670005` 与 `DataSize=64` 输入，判到 6.9 且回答为真，自检没有拒绝行 |
| 开发板上 PanVK 报告的长向量（`VK_EXT_shader_long_vector`、`longVector`、`maxVectorComponents`） | 未确认 | 假 kmod 设备上的单测（`--device-info` 有扩展行，`lv8` 与 `lv1024` 编译时前端没有能力警告）；第 9 条的 `longvec:` 一行可以确认这三项 |

## 验证记录

开发板上的结论写入下表。

| 日期 | 驱动包 | 结论 |
|---|---|---|
