# 着色器模型 6.x 编译缺口的参考

上级：[着色器模型 6.x 的编译缺口](README.md)。做法、理由、长向量的表示与框架见 [design.md](design.md)，测试见 [testing.md](testing.md)。

## 1004 的类型化资源 64 位原子

| 项 | 内容 |
|---|---|
| 字段 | `AtomicInt64OnTypedResource`（`D3D12DDI_SHADER_CAPS_0082` 版起） |
| 取值 | 表值的 `image_int64_atomics`（`shaderImageInt64Atomics`）为真，且报出的最高档不低于 6.6 时为真；按架构 10 的表值判到 6.9，因此为真 |
| 回答函数 | `d3d12_sm_answer_typed_int64`（`d3d12_sm_rules.h`），由 `caps_shader`（`d3d12_caps.c`）调用 |
| 诊断位 | 字段名 `AtomicInt64OnTypedResource`，写进 `RK_D3D12_SM_FALSE` 时回答假，写进 `RK_D3D12_SM_TRUE` 时仅按 GPU 是否支持回答、不看最高档；两者同名时假优先。GPU 不支持时强制置真也回答假 |
| 回答行 | 1004 的回答行在 `Native16BitOps=…` 之后写 `AtomicInt64OnTypedResource=TRUE` 或 `=FALSE` |

为假或被开关改写时写一行原因，四类各写第一次，此后仅计数：

| 触发 | 日志行原文 |
|---|---|
| GPU 不支持 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: the GPU does not support 64-bit atomics on storage images and texel buffers, the table value of shaderImageInt64Atomics is false` |
| 最高档低于 6.6，未被开关改写 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: the GPU supports 64-bit atomics on typed resources (shaderImageInt64Atomics), but the D3D12 runtime requires shader model 6.6 for this field and fails device creation with 0x887a0020 otherwise; the shader model is <x.y>` |
| 强制置假 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: forced by RK_D3D12_SM_FALSE` |
| 强制置真且最高档低于 6.6 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=TRUE: forced by RK_D3D12_SM_TRUE, the shader model is <x.y> (the D3D12 runtime requires 6.6 for this field)` |

不支持图像 64 位原子的内部设备收到声明 `Int64ImageEXT` 的码流时，`panvk_d3d12_spirv_caps_supported` 拒绝编译，返回 `VK_ERROR_FEATURE_NOT_PRESENT`，原因行写出 `OpCapability Int64ImageEXT (5016)`。

## subgroupSupportedStages

| 条件 | 取值 | 阶段 |
|---|---|---|
| 第 10 代，`RK_VK_GS` 未设或不为 0 | `0x3f` | 顶点、外壳、域、几何、片元、计算 |
| 第 10 代，`RK_VK_GS=0` | `0x30` | 片元、计算 |
| 第 12、13 代 | `0x30` | 片元、计算 |
| 第 10 代、几何开关打开（`RK_VK_GS` 未设或不为 0）、`RK_VK_MESH` 未设或不为 0（缺省开）三者同时成立（`panvk_mesh_shader_enabled`） | 在第一行的基础上另加 `0x80`，共 `0xbf` | 第一行的六个阶段另加网格 |

- 生效时机：开关在进程里读一次（`panvk_has_geometry_shaders`）。
- D3D12 的表值（`d3d12_sm_inputs_for_arch`）：架构 10 是 `0x3f`（取几何开关的缺省），架构 12、13 是 `0x30`。判定在 6.0 一级仅看片元与计算两位，1012 与 1004 的回答不随这一项变化。`RK_VK_GS=0` 时内部设备报告 `0x30`，与表值不同，判定结果相同。
- 着色器缓存键（`panvk_hash_state`）计入这一项。

`panvk_spv_to_pnir --device-info` 写出与本模块有关的三行：

```
feature shaderImageInt64Atomics 1
feature storageInputOutput16 1
property subgroupSupportedStages 63
```

`RK_VK_GS=0` 时第三行是 `property subgroupSupportedStages 48`。

## 着色器对象与序列化

| 项 | 内容 |
|---|---|
| `panvk_shader::uses_lane_ops` | 顶点与域着色器用了与通道组成有关的子组运算、且编译时阶段位含该阶段时为真；为真的着色器一定编了软件变体 |
| 序列化 | 顶点与域着色器在"写内存"一位之后多写一个字节 |
| `PANVK_SHADER_BINARY_FORMAT_VERSION` | 11（`panvk_cache_uuid.h`；版本 10 起片元着色器多写重心坐标的三项，版本 11 起编译环境多一个字节 `subgroupSupportedStages`）。版本 10 及以前的二进制不再命中；其中版本 8 的顶点着色器把同批选出的 mediump 槽按 32 位写，与按 16 位读的片元着色器不配 |

## 判断函数

| 函数 | 所在文件 | 作用 |
|---|---|---|
| `panvk_nir_uses_lane_dependent_subgroup_ops` | `panvk_vs_sidefx.h` | 降低前的 NIR 是否用了与通道组成有关的子组运算 |
| `panvk_vs_lane_ops_sw_variant_needed` | `panvk_vs_sidefx.h` | 阶段位含该阶段且用了这类运算时为真 |
| `panvk_vs_compute_route_needed` | `panvk_vs_sidefx.h` | 写内存一项与子组一项取"或"；编译时决定多编软件变体，绘制时决定绑直通几何着色器 |
| `is_lane_dependent_op` | `src/poly/nir/poly_nir_lower_gs.c` | 与 `panvk_intrinsic_is_lane_dependent` 相同的集合，决定几何着色器要转交哪些结果 |

## 日志行

顶点或域着色器用了这类运算、阶段位却不含该阶段时（几何链不可用），每个阶段第一次写全文：

```
panvk: <stage> shader 0x<散列> uses subgroup operations whose result depends on the lane layout; the compute route is unavailable (subgroupSupportedStages=0x<阶段位> on v<架构> does not include the <stage> stage), compiled for the hardware vertex stage
```

此后在第 2、4、8……次各写一行计数：

```
panvk: <stage> shaders with lane dependent subgroup operations compiled for the hardware vertex stage again, <n> times so far
```

- `<stage>` 是 `vertex` 或 `tess eval`；`<散列>` 是着色器源码的 BLAKE3。
- 几何链可用时这两行不出现。

几何着色器的转交字数超过上限时，每次编译写一行：

```
poly GS <着色器名> (source_blake3 0x<散列的首个字>): forwarded atomic/subgroup results need <n> words per invocation, limit is 1024; results beyond the limit read as 0 in the rasterization stage
```

## 两项 16 位降低的入口

| 降低 | 入口 | 状态 |
|---|---|---|
| 纹理与图像结果的 16 位折叠 | `bifrost_compile.c` 的 `bi_opt_16bit_tex_image`，在 `bifrost_compile_shader_nir` 里 `bi_optimize_nir` 之前调用；写 16 位图像数据由 `bi_emit_image_store` 按源类型选寄存器格式 | 第 10 代起生效 |
| 顶点输出的 16 位 varying | `panvk_vX_shader.c` 的 `compile_shaders`：`mediump_vary16_candidates` 取候选槽（内部调用 `pan_nir_mediump_vary16_vs_candidates`）；片元着色器 I/O 降低之后调用 `pan_nir_lower_mediump_vary16_fs`，返回改按 16 位读的槽；顶点着色器两个变体 I/O 降低之后调用 `pan_nir_lower_mediump_vary16_vs`。三个函数在 `bifrost_compile.c`，声明在 `pan_nir.h` | 第 10 代起，仅在同一批里恰是顶点着色器加片元着色器、顶点着色器不带流输出时生效 |

三个函数的输入与输出：

| 函数 | 输入 | 返回 |
|---|---|---|
| `pan_nir_mediump_vary16_vs_candidates(vs)` | I/O 降低之前的顶点着色器 | `VAR0`～`VAR31` 中输出变量全是 mediump 32 位浮点的槽，按 `gl_varying_slot` 记位；带流输出时为 0 |
| `pan_nir_lower_mediump_vary16_fs(fs, candidates)` | I/O 降低之后的片元着色器与候选掩码 | 改按 16 位读的槽：候选去掉平直插值、当纹理坐标用、按 noperspective 插值与有非 mediump 32 位浮点读的槽 |
| `pan_nir_lower_mediump_vary16_vs(vs, mask)` | I/O 降低之后的顶点着色器与片元着色器按 16 位读的槽 | 有改动时为真；这组槽的写改为 16 位 |

## 统计脚本

`mesa/tests/tools/fp16-stats.py` 统计 `pan_nir_replay` 重编出的着色器里与 FP16 有关的指令，以及各阶段、每份着色器的指令数与寄存器数。只读取文本，只用标准库。

取一次读数：

1. 设环境变量 `PAN_NIR_DUMP_DIR` 为一个空目录，运行 `d3d12_shader_compile_test.exe` 与 `d3d12_gfx_shader_compile_test.exe`，后者的标准输出存为 `gfx.txt`。
2. 重编并写出反汇编：

   ```
   pan_nir_replay.exe --disasm <反汇编目录> <转储目录> > replay.csv
   ```

3. 统计：

   ```
   python -I mesa\tests\tools\fp16-stats.py <反汇编目录> replay.csv gfx.txt
   ```

结果：

| 输出行 | 含义 |
|---|---|
| `packed_v2f16 <n>` | 打包的 16 位运算（助记符带 `.v2f16`） |
| `scalar_f16 <n>` | 标量 16 位运算（`.f16`） |
| `cvt_f32_to_f16 <n>`、`cvt_f16_to_f32 <n>` | 两个方向的精度转换（`F32_TO_F16`、`V2F32_TO_V2F16`、`F16_TO_F32`、`V2F16_TO_V2F32`） |
| `fp32_alu <n>` | 32 位的 `FADD`、`FMA`、`FMIN`、`FMAX` |
| `stage <阶段> shaders=<n> instrs=<n> registers=<n>` | 按阶段汇总；IDVS 的顶点着色器另有 `vertex.varying` 一行 |
| `<散列> <阶段> instrs=<n> registers=<n> v2f16=<n> cvt=<n>` | 每份着色器一行。依次追加：有 `vertex.varying` 一行时加 `varying_instrs=<n> varying_registers=<n>`；重放结果不是 `match` 时加 `status=<结果>`；有语料名时加 `name=<语料名>`，散列相同的几份语料用 `+` 连接 |
| `fp16-stats: done (<n> file(s))` | 末行 |

`gfx.txt` 里 `info fp16 binary <语料名> variant <n> <阶段>: <n> bytes, xxh64 <散列>` 一行给出语料名与转储散列的对应；散列与 `PAN_NIR_DUMP_DIR` 转储的文件名同一算法。

## SPIR-V 长向量

### SPIR-V 前端的两项选项

`struct spirv_to_nir_options`（`src/compiler/spirv/nir_spirv.h`）为长向量新增两项，只在码流声明 `LongVectorEXT` 时起作用：

| 字段 | 含义 | PanVK 的取值 | 缺省值 |
|---|---|---|---|
| `native_vector_sizes_mask` | 另外保留为 NIR 向量的分量数位掩码（位 n 表示 n 个分量）。2、3、4 总是 NIR 向量，1 个分量按标量处理，其余分量数降成数组 | 0 | 0 |
| `max_vector_components` | 分量数的上限。超过时前端失败；声明 `LongVectorEXT` 时要求不小于 1024 | 物理设备的 `maxVectorComponents`，即 1024 | 0 |

- PanVK 在 `panvk_get_spirv_options`（`panvk_vX_shader.c`）里填 `max_vector_components`；`native_vector_sizes_mask` 不填，保持 0。
- 命令行工具 `spirv2nir` 在 Vulkan 环境下给 `max_vector_components = 1024`。
- 缺省值 0 时，声明 `LongVectorEXT` 的码流在能力处理时失败（见下面"失败信息"）。

### PanVK 报告的扩展、特性与属性

所有架构都报告，代码没有 `PAN_ARCH` 条件（`panvk_vX_physical_device.c`）：

| 项 | 名称 | 取值 |
|---|---|---|
| 设备扩展 | `VK_EXT_shader_long_vector` | 报告 |
| 特性 | `VkPhysicalDeviceShaderLongVectorFeaturesEXT::longVector` | `VK_TRUE` |
| 属性 | `VkPhysicalDeviceShaderLongVectorPropertiesEXT::maxVectorComponents` | 1024 |

- 1024 是规范 Required Limits 表里 `maxVectorComponents` 的最小值 [参考: ext-src/vulkan-docs/chapters/limits.adoc:7498]。
- `longVector` 为真时，Vulkan 运行时的 `vk_physical_device_get_spirv_capabilities` 在 SPIR-V 能力里打开 `LongVectorEXT`。
- 离线编译工具 `panvk_spv_to_pnir --device-info` 的输出里有一行 `extension VK_EXT_shader_long_vector`。该工具的特性与属性清单不含 `longVector` 与 `maxVectorComponents`，这两项不出现在输出里。

### 失败信息

前端的失败经 `vtn_fail` 写出，`spirv_to_nir` 返回空。原因串原文：

| 触发 | 原因串 |
|---|---|
| 声明 `LongVectorEXT` 而分量数大于 `max_vector_components` | `Vector component count <n> exceeds the target maximum <上限>` |
| 分量数为 0；未声明 `LongVectorEXT` 而用 `OpTypeVectorIdEXT`；未声明 `LongVectorEXT` 而分量数不是 2、3、4（OpenCL 的 `Vector16` 另允许 8 与 16） | `Invalid component count for vector type` |
| `OpTypeVectorIdEXT` 的分量数不是 32 位整数常量 | `Component Count for OpTypeVectorIdEXT must be a 32-bit integer constant` |
| 声明 `LongVectorEXT` 而 `max_vector_components` 小于 1024 | `VK_EXT_shader_long_vector requires max_vector_components to be at least 1024` |
| 声明 `LongVectorEXT` 而环境不是 Vulkan | `LongVectorEXT is only supported in the Vulkan environment` |
| 能力不在 `implemented_capabilities` | `Unimplemented SPIR-V capability: <名字> (<编号>)` |

能力不在 `spirv_to_nir_options` 的 `capabilities` 里时只写一行警告、不失败：

```
Unsupported SPIR-V capability: <名字> (<编号>)
```

PanVK 报告 `longVector` 之后，长向量码流不再出现 `Unsupported SPIR-V capability: LongVectorEXT (5425)` 一行。

离线编译工具遇到前端失败时退出码为 1，标准错误另有一行 `<note 文件> spirv to nir failed: spv=<文件> VkResult=<值>`。

### NIR 的循环合并

| 项 | 内容 |
|---|---|
| 函数 | `bool nir_opt_loop_fuse(nir_shader *shader)`，声明在 `nir.h` |
| 返回值 | 合并了至少一对循环时为真；没有可合并的循环时为假，NIR 不变 |
| 调用者 | Mali 的 `bi_optimize_loop_nir`，在 `nir_lower_vars_to_ssa` 之后 |
| 合并条件 | 见 [design.md](design.md) 的"循环合并"一节 |

### 上游来源

| 来源 | 内容 | 本机位置 |
|---|---|---|
| mesa 合并请求 45181（"spirv, anv: Implement SPV_EXT_long_vector"） | 39 个提交；本模块移植其中 37 个。intel 的两个提交（intel 编译器接入循环合并、anv 报告长向量）不移植，改为 Mali 与 PanVK 的对应改动 | 差异与元数据 [参考: ext-src/fdo-mesa-mr45181-long-vector/SOURCE.md 头提交 307e4b6d857a202fd899ebc3fb550169d16cf795，基点 fef00314b672e7c88b37e5054a1c7226352ec8d8]；逐提交补丁 [参考: ext-src/mesa-mr45181/SOURCE.md 不移植的两个提交 c5df13c5 与 307e4b6d] |
| mesa 合并请求 45411（"spirv: Move constant handling to its own file"） | 第一个提交新建 `vtn_constants.c` 并移入常量处理；本模块只取这一个提交，第二个提交拆出的 `vtn_handle_spec_constant_op` 不取 | [参考: ext-src/mesa-vtn-constants-split/SOURCE.md 第一个提交 0328bb92ca12533e6a389069638d414dbfb2bacb，第二个提交 96aea8aa7595d47abe9e24b434e1ced4199e4a60] |
| mesa 主线的 SPIR-V 头与文法 | `SpvCapabilityLongVectorEXT = 5425`、`SpvOpTypeVectorIdEXT = 5288` | [参考: ext-src/mesa-main/src/compiler/spirv/spirv.h:1304] |
| Vulkan-Headers v1.4.337 | `VK_HEADER_VERSION 337`，`vk.xml` 含 `VK_EXT_shader_long_vector` | [参考: ext-src/vulkan-headers-v1.4.337/SOURCE.md] |
| SPV_EXT_long_vector 规范 | 能力 5425、`OpTypeVectorIdEXT` 5288、存储类的限制 | [参考: ext-src/khr-spirv-long-vector/SPV_EXT_long_vector.asciidoc] |
| VK_EXT_shader_long_vector 提案 | 扩展的特性与属性 | [参考: ext-src/vulkan-docs/proposals/VK_EXT_shader_long_vector.adoc] |
