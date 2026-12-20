# 着色器模型报告的设计

本文件写着色器模型的逐级判定、两处输入来源、判定到 6.9 的条件，以及 6.2 一级不检查 `denormBehaviorIndependence` 的理由。1012 与 1004 的逐项取值、日志行原文见 [reference.md](reference.md)；单测与上板核对项见 [testing.md](testing.md)。

## 判定是纯函数

判定收在 `src/panfrost/d3d12/d3d12_sm_rules.h`，header-only，不引 Vulkan 头，不做系统调用、不读模块状态、不写日志。输入是 `struct d3d12_sm_inputs`，字段名按 Vulkan 的特性与属性名书写；子组阶段与子组操作的位用本头的常量，取值与 Vulkan 的位相同。输出是最高一档正式版 `D3D12DDI_SHADER_MODEL` 与第一个不满足的条件名（`const char *`，按 Vulkan 字段名书写，例如 `computeDerivativeGroupLinear`）。

| 输入字段 | 来源 | 判定用途 |
|---|---|---|
| `min_subgroup_size`、`max_subgroup_size` | `minSubgroupSize`、`maxSubgroupSize` | 6.0 要求最小值不小于 4；6.6 一级在两者相等时视为波宽固定 |
| `subgroup_ops`、`subgroup_stages` | `subgroupSupportedOperations`、`subgroupSupportedStages` | 6.0 要求六项操作与片元、计算两个阶段；其余阶段位不参与判定 |
| `scalar_block_layout`、`uniform_buffer_standard_layout` | 同名特性 | 6.0 要求二者之一 |
| `shader_int16` | `shaderInt16` | 6.0 要求为真 |
| `denorm_preserve_f32`、`denorm_ftz_f32` | `shaderDenormPreserveFloat32`、`shaderDenormFlushToZeroFloat32` | 6.2 要求都为真 |
| `compute_derivative_linear` | `computeDerivativeGroupLinear` | 6.6 要求为真 |
| `buffer_int64_atomics` | `shaderBufferInt64Atomics` | 6.6 要求为真；适配器一侧的表值供 1004 的 `AtomicInt64OnDescriptorHeapResource` |
| `shader_int8` | `shaderInt8` | 6.6 要求为真 |
| `required_subgroup_size_compute` | `requiredSubgroupSizeStages` 含计算阶段 | 6.6 要求为真，或波宽固定（最小值等于最大值） |
| `maximal_reconvergence`、`quad_control` | `shaderMaximalReconvergence`、`shaderQuadControl` | 6.7 要求都为真 |
| `shader_draw_parameters` | `shaderDrawParameters` | 6.8 要求为真 |
| `shader_float16`、`shader_int16`、`storage_buffer_16bit` | 同名特性 | 6.9 要求为真；`shader_float16` 与 `storage_buffer_16bit` 的表值另供 1004 的 `Native16BitOps` |
| `shader_int64` | `shaderInt64` | 6.9 要求为真；表值另供 1004 的 `Int64Ops` |
| `maintenance9` | `maintenance9` | 6.9 要求为真 |
| `long_vector`、`max_vector_components` | `VK_EXT_shader_long_vector` 的 `longVector` 与 `maxVectorComponents` | 6.9 要求为真、不小于 1024 |
| `compute_derivative_quads` | `computeDerivativeGroupQuads` | 不参与判定；供翻译选项 `COMPUTE_SHADER_DERIVATIVES_QUAD` |
| `storage_image_multisample` | `shaderStorageImageMultisample` | 不参与判定；供 1079 的 `WriteableMSAATexturesSupported` |
| `maintenance8` | `maintenance8` | 不参与判定；供 1079 的 `AdvancedTextureOpsSupported` |
| `storage_image_sample_counts`、`sampled_image_color_sample_counts` | `storageImageSampleCounts`、`sampledImageColorSampleCounts` | 不参与判定；供 1079 的 `WriteableMSAATexturesSupported` |
| `shared_int64_atomics`、`image_int64_atomics` | `shaderSharedInt64Atomics`、`shaderImageInt64Atomics` | 不参与判定；前者的表值供 1004 的 `AtomicInt64OnGroupShared`；1004 的 `AtomicInt64OnTypedResource` 按 `shaderImageInt64Atomics` 与报出的最高档判定，两者都满足且最高档不低于 6.6 时回答真 |
| `integer_dot_product` | `shaderIntegerDotProduct` | 不参与判定 |

翻译选项不读这份输入，读设备对象上的能力结构 `struct d3d12_shader_caps`（`d3d12_shader_caps.h`），字段与上表同源。

条件名用于日志，因此按 Vulkan 字段名书写，不另造简称。判定的一处结构选择：不包含 Vulkan 1.1 的 `subgroupSize`，6.0 一级按 `minSubgroupSize` 判。原因：PanVK 把 `subgroupSize`、`minSubgroupSize` 与 `maxSubgroupSize` 报告为同一个值（`pan_subgroup_size`，架构 9 及以上是 16），取最小值一侧与取 `subgroupSize` 结果相同。

## 逐级条件与次序

判定从 6.0 往上逐级检查。某一级有条件不满足时，结果停在它下面的一档，并记下这一级第一个不满足的条件。条件与次序取自 vkd3d-proton 的 `d3d12_device_caps_init_shader_model` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9785-9964]。

| 档位 | 条件 | 本驱动的取值 |
|---|---|---|
| 5.1 | 起点。6.0 的任一条不满足时停在这一档 | — |
| 6.0 | 子组宽不小于 4；子组操作含基本、投票、算术、ballot、shuffle、quad 六项；子组阶段含片元与计算；`scalarBlockLayout` 或 `uniformBufferStandardLayout`；`shaderInt16` | 全部满足 |
| 6.1 | 没有硬性要求。视图号与重心坐标是可选特性 | 满足 |
| 6.2 | `shaderDenormFlushToZeroFloat32` 与 `shaderDenormPreserveFloat32` 都为真 | 满足 |
| 6.3 | 没有硬性要求。这一档的对象是光线追踪库 | 满足 |
| 6.4 | 没有硬性要求。变量速率着色是可选特性 | 满足 |
| 6.5 | 没有硬性要求。WaveMulti 与 WaveMultiPrefix 由普通子组操作实现 | 满足 |
| 6.6 | `computeDerivativeGroupLinear`、`shaderBufferInt64Atomics`、`shaderInt8`；计算阶段在 `requiredSubgroupSizeStages` 里，或波宽固定 | 满足 |
| 6.7 | `shaderMaximalReconvergence` 与 `shaderQuadControl` | 满足 |
| 6.8 | `shaderDrawParameters` | 满足 |
| 6.9 | 依次 `shaderFloat16`、`shaderInt16`、`storageBuffer16BitAccess`、`shaderInt64`、`maintenance9`、`longVector`、`maxVectorComponents` 不小于 1024 | 满足 |

- 6.6 的子组大小一条在波宽固定时自动满足：`minSubgroupSize` 等于 `maxSubgroupSize` 时，着色器要求的任何子组大小都能落在这个宽度上。PanVK 在架构 9 及以上把两者都报告 16，因此本驱动由这一条放行。6.6 的其余三项在架构 10 及以上由 PanVK 报告为真：计算着色器导数扩展与两个特性随 `PAN_ARCH >= 10` 报告，缓冲区 64 位原子与 8 位整数一直报告。
- 6.7 的两项在内部设备上随扩展启用：`VK_KHR_shader_maximal_reconvergence` 与 `VK_KHR_shader_quad_control` 在架构 10 的报告里都有，两个特性在启用特性表里。
- 6.8 的起点与顶点起始位置映射到 Vulkan 的 `BaseVertex` 与 `BaseInstance`，条件是 `shaderDrawParameters` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9950-9960]。内部设备启用了这一项（启用名单第 53 项），适配器一侧的表值也为真。
- 6.9 的七条按上表次序判：前四条是提案 0044 的原生 16 位与 64 位整数，第五条要 `VK_KHR_maintenance9` 的 `maintenance9`，后两条要 `VK_EXT_shader_long_vector` 的 `longVector` 与 `maxVectorComponents`（门槛 1024）。PanVK 报告这项扩展、`longVector` 与 1024，内部设备启用 `longVector`，因此判定到 6.9。规则见[着色器模型 6.9](../sm69/design.md)。
- 6.6～6.8 三级的条件在判定函数里写全，由同一份代码从 6.0 往上判；按现有的表值与启用名单，三级全部满足。6.9 一级同样写全，七条全部满足。

## 两处输入来源

能力是适配器上的查询，回答时不一定建过设备；翻译选项要按内部逻辑设备实际启用的特性定。两处用同一个判定函数，输入不同。

| 来源 | 何时取 | 输入 | 用途 |
|---|---|---|---|
| 适配器的硬件事实与按架构号的表值 | `pfnGetCaps` 回答 1012、1004、1077、1079 与 1091 时；建设备时核对一次 | `d3d12_sm_rules_for_adapter`：由打开适配器时读到的 GPU 号换算架构号，再取 `d3d12_sm_inputs_for_arch` 的表值 | 1012 的模型列表；1004 的 `Native16BitOps`、`AtomicInt64OnTypedResource`、`AtomicInt64OnGroupShared` 与 `AtomicInt64OnDescriptorHeapResource`；1079 与 1091 的条件 |
| 设备上启用的特性与属性 | 建设备时，内部逻辑设备建成之后一次 | 后端表 `shader_caps` 一项返回的能力结构，经 `d3d12_shader_caps_sm_inputs` 换成判定输入 | 存进设备对象；翻译选项读其中的能力结构 |

- 适配器一侧的规则仅在 `d3d12_sm_rules_for_adapter`（`d3d12_sm_rules.h`）一处。能力回答（`caps_shader_model`）与建设备时的核对（`d3d12_device_adapter_shader_model`）都调它，再按各自的场合写原因行。函数本身不写日志，结果里的 `basis` 区分三种依据：按表值判定、没有硬件事实、架构号没有表值。
- 表值取自 PanVK 物理设备的报告，仅取本模块会启用的特性与判定、能力回答所用的属性。三个架构的取值除子组阶段外逐项相同：计算着色器导数、四元组控制、最大重汇合、多重采样存储图像、`shaderDrawParameters`、`maintenance8`、`shaderInt64`、`maintenance9` 与图像 64 位原子为真；6.9 的长向量两项取真与 1024（PanVK 在各架构报告 `VK_EXT_shader_long_vector`）；波宽对 9 以上一律是 16，两项采样数掩码都是 1 倍与 4 倍。因此三个架构共用一份表，仅子组阶段按架构分开；某一代另有分叉时同样按架构拆开。
- 子组阶段的表值：架构 10 是顶点、外壳、域、几何、片元与计算（`0x3f`），取几何开关的缺省（打开）；架构 12、13 是片元与计算（`0x30`）。PanVK 仅在几何链可用时报告四个图形阶段，这些阶段的子组运算改在计算上执行，见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/design.md)（`UMC-CC-SM6`）。判定在 6.0 一级仅看片元与计算两位，多出的四位不改变判定；`RK_VK_GS=0` 时内部设备报告 `0x30`，与表值不同，判定结果相同。
- 表值的判定项全部满足，判到 6.9，没有不满足的条件名。`shaderImageInt64Atomics` 为真，1004 的 `AtomicInt64OnTypedResource` 在最高档不低于 6.6 时回答真。其余判定项与表值一致，内部逻辑设备启用的特性与表值相同。
- 适配器在判定之后按本驱动报告的 DDI 构建号截断：最高档为 6.9 而构建号小于 118 时截到 6.8，写一行原因，1012 的回答行写 `capped_by=DDI build 0118`。截断函数 `d3d12_sm_rules_cap_for_ddi` 是纯函数。设备一侧不做这一步：翻译选项与设备型号不依赖 DDI 构建号。本驱动报告 118，判定到 6.9 时不截断；这一步只在单测把构建号设成小于 118 时才有可观察的结果。
- 当适配器私有信息里没有 GPU 号（旧内核驱动，或设备尚未启动）时，硬件事实不明，适配器按 6.0 回答，列表是 5.1 与 6.0 两项，并写一行原因。当 GPU 号换算出的架构号不在 10、12、13 里时，同样按 6.0 回答并写一行原因。这两种情况不是判定里的条件，结果里没有条件名。
- 设备上的结果与适配器回答不同时，建设备写一行原因（设备上的型号、适配器回答的型号与适配器那一档的来历），设备保留自己的结果，建设备不失败。按现有的表值与启用名单，两处都判到 6.9，这一行不出现。
- 后端没有交能力（`shader_caps` 为空或返回假）时，设备按 6.0 处理并写一行原因，翻译选项按没有能力处理，建设备不失败。

## 判定到 6.9

本驱动的判定写全 6.0～6.9，判到 6.9，没有不满足的条件。6.6 一级的四条（线性组导数、缓冲区 64 位原子、8 位整数、计算阶段的子组大小要求）在架构 10 及以上都满足：PanVK 从架构 10 起报告计算着色器导数扩展与两个特性，缓冲区 64 位原子与 8 位整数一直报告，波宽固定为 16 使子组大小一条自动满足。6.7 的两项随两个扩展在内部设备上启用；6.8 的 `shaderDrawParameters` 一直启用。

6.9 的七条都满足：原生 16 位的三项、`shaderInt64`、`maintenance9`、`longVector` 与 `maxVectorComponents = 1024`。长向量两项来自 PanVK 报告的 `VK_EXT_shader_long_vector`，内部设备在物理设备报告时启用 `longVector`；长向量的编译支持见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/README.md)。物理设备不报告这项扩展时，`long_vector` 为假、`max_vector_components` 为 4，判定停在 6.8，适配器写一行 `shader model capped at 6.8: longVector is false`。

1012 的列表因此是 5.1 与 6.0～6.9 十一项，回答行不带 `capped_by=`。`[WaveSize]`、64 位原子与计算导数这些 6.6～6.8 的语法由运行时按报出的档位放行；驱动一侧仍实现波大小核对，单测用 `cs_6_6`～`cs_6_8` 的语料覆盖。6.9 的语法要运行时识别 6.9 正式版 `0x00060095` 才放行；开发板现装的运行时不识别这一项，把最高档截到 6.8（[运行时对能力的查询](../../loading/caps/platform.md)）。驱动内部接受 `cs_6_9` 的语料并编成 Mali 二进制（见[着色器模型 6.9](../sm69/design.md)）。

## 6.2 一级不检查 denormBehaviorIndependence

vkd3d-proton 在 6.2 一级先要求 `denormBehaviorIndependence` 不是 `NONE`，再检查两项 FP32 属性。本驱动仅检查两项 FP32 属性。理由如下。

- DXIL 仅控制 FP32 的反规格化：`fp32-denorm-mode` 有 `ftz`、`preserve` 与 `any` 三个取值。D3D12 要求 FP16 与 FP64 保留反规格化，翻译库对此有断言（`dxil_converter.cpp` 的 `emit_execution_modes_post_code_generation`：“Float16 and Float64 require denorms to be preserved in D3D12.”）。因此 D3D12 仅会请求两种组合：FP32 冲零加 FP16 保留，FP32 保留加 FP16 保留。
- Mali 第 9 代以后的着色器描述符有冲零方式字段，取值为保留、`DX11`（FP32 冲零、FP16 保留）、全部冲零与 `Abrupt`（`src/panfrost/genxml/v10.xml` 的 `Flush to zero mode`）。PanVK 的 `shader_ftz_mode`（`panvk_vX_shader.c`）按着色器的执行方式选用前三种：FP32 与 FP16 都冲零用全部冲零，仅 FP32 冲零用 `DX11`，都不冲零用保留。D3D12 所需的两种组合都有对应的取值。
- 硬件缺的只有“FP16 冲零、FP32 保留”一种。同一函数的注释写明 “We don't have a "flush FP16, preserve FP32" mode”。PanVK 在架构 9 及以上把 `denormBehaviorIndependence` 报告为 `NONE`，目的是使 Vulkan 应用无法请求这一种组合；D3D12 不会请求这一种。
- vkd3d-proton 运行在任意 Vulkan 驱动上，仅能按属性表判断。它对 NVIDIA 驱动也不按属性表判断这两项 FP32 属性（同一段注释：“shaderDenorm handling appears to work just fine on NV, despite the properties struct saying otherwise”）[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9835-9855]。本驱动的翻译结果仅交给 PanVK，硬件事实可以按两个 FP32 属性核对。
- 不改 PanVK 的报告：报告 `ALL` 与硬件不符；报告 `32_BIT_ONLY` 要同时把 `shaderDenormFlushToZeroFloat16` 改假，Vulkan 应用才无法请求硬件缺少的那种组合，这会改变 Vulkan 一侧的行为。
- 这一条的前提由探针的 `sm6_denorm` 一项在开发板上核对：FP32 冲零与保留有差别，FP16 的反规格化在两种模式下都保留。这一项不通过时前提不成立，判定退回 vkd3d-proton 的条件，本驱动报告 6.1。

## 由最高一档列出 1012

1012 要求的不是一档，而是一份列表。列表由 `d3d12_sm_rules_list` 从 5.1 逐档写到最高一档，取值是 `*_RELEASE_*` 一档；最高一档为 6.9 时多写一项本地的 `D3D12_SM_6_9_RELEASE_0118`（`0x00060095`）。运行时对这份列表有三条核对，任一条不成立都按 `0x887A0020` 终止建设备（`D3D12Core.dll` 10.0.26100 的校验串）：列表里必须有 5.1；至少有一个正式版；正式版从报告的最高一档往下连续，不得跳档。按本表写出的列表三条都满足。

列表的容量按调用方给出的个数截断写入，返回值仍是全部个数，调用方据此回答实际个数。当运行时提供的数组仅有两格时，驱动仅写 5.1 与 6.0 两项，个数仍回答判定得到的个数。

回答行的末尾写 `capped_by=`：停在某一条时写条件名，`RK_D3D12_SM_MAX` 截断时写开关名，DDI 构建号不到 118 而截到 6.8 时写 `DDI build 0118`；两处都生效时写开关名，因为它发生在后。现驱动判到 6.9，缺省回答行不带 `capped_by=`。

## 运行时一致性核对与诊断开关

`d3d12_sm_runtime_reject` 把运行时在 1005 之后、1062 之前做的十一条一致性核对写成纯函数：输入是 1012 的最高正式版与 1004、1006、1079 的相关字段，按运行时的代码次序返回第一条违反的校验串，全部满足返回 `NULL`。字段、最低档、层级边界与校验串原文见[运行时对能力的查询](../../loading/caps/platform.md)的"1005 之后的着色器模型一致性核对"。依据是 x64 版 `D3D12Core.dll` 10.0.26100.9549 的反汇编。

`AtomicInt64OnDescriptorHeapResource` 不进入纯函数的输入：最高档低于 6.6 时运行时直接清零，不报错。试验版档位触发的静默清零也不进入函数；本驱动只报正式版，违反时走报错分支。

1004 的回答函数填完结构后，用实际写入的字段自检一次。本版结构没有的字段按 0；1006 的 `BarycentricsSupported` 由与 1006 回答同一个纯函数给出（架构 10、12、13、`RK_VK_GS` 不为 `"0"`、报出的最高档不低于 6.1），1079 的两项由与 1079 回答同一个取值函数给出，自检与运行时收到的回答因此一致。自检失败只写一行原因，不改回答，这样诊断开关强制置真时仍由运行时自己拒绝。缺省回答必须自洽：GPU 支持 `shaderSharedInt64Atomics` 或 `shaderImageInt64Atomics`，但最高档低于 6.6 时，`AtomicInt64OnGroupShared` 与 `AtomicInt64OnTypedResource` 回答假；`Native16BitOps` 同样受 6.2 的最低档约束。另有一项 6.9 的自检：最高档为 6.9 时 `Native16BitOps`、`WaveOps` 与 `Int64Ops` 必须为真，缺一项时写一行原因、不改回答，规则见[着色器模型 6.9](../sm69/design.md)。

三个诊断开关仅改报告给运行时的回答，缺省与上述正式回答相同：

| 开关 | 设计 |
|---|---|
| `RK_D3D12_SM_MAX` | 仅把报出的最高档向下截到 `6_0`～`6_9`；1004、1012、1079 与 1091 共用截断后的档位。不改建设备时的判定、设备对象上的型号与翻译选项 |
| `RK_D3D12_SM_FALSE` | 强制 1004 的 `Native16BitOps`、`AtomicInt64OnGroupShared`、`AtomicInt64OnTypedResource` 中列出的字段回答假，用于按字段二分 |
| `RK_D3D12_SM_TRUE` | 仅按 GPU 是否支持回答列出的字段，不看运行时要求的最低档，用于复现不一致回答；不能把 GPU 不支持的字段置真，与 `SM_FALSE` 同名时假优先 |

## 1006 的重心坐标

1006 的 `BarycentricsSupported` 按适配器的硬件事实、几何着色器开关与报出的最高着色器模型判定，是 `d3d12_caps_rules.h` 的纯函数 `d3d12_caps_barycentrics_for_adapter`：

| 条件 | 回答 | 依据 |
|---|---|---|
| 架构号 10、12、13，`RK_VK_GS` 不为 `"0"`，报出的最高档不低于 6.1 | 真，写一行说明 | PanVK 在这三档且几何链可用时报告 `VK_KHR_fragment_shader_barycentric` 与 `fragmentShaderBarycentric`，内部设备随它们启用；重心坐标由几何链模拟 |
| 适配器私有信息里没有 GPU 号 | 假，写一行原因 | 架构不明，无法确认几何链 |
| 架构号不是 10、12、13 | 假，写一行原因 | PanVK 只在这三档报告 |
| `RK_VK_GS` 为 `"0"` | 假，写一行原因 | 几何链随开关关闭，模拟不可用 |
| 报出的最高档低于 6.1 | 假，写一行原因 | 运行时的校验要求 `BarycentricsSupported` 与 6.1 一致 |

建设备之后 `d3d12_device.c` 按设备图形能力里的 `fragment_shader_barycentric` 核对一次：两侧不同时写一行原因，写出设备取值、适配器回答与依据，不改 1006 已向运行时报告的回答，也不让建设备失败。两侧相同时不写。取不到图形能力时写一行原因、不做核对。判定与视图实例化同一写法，规则见 [SM 6.1～6.4 其它](../sm61-64/design.md)。

## 1079 的两项与着色器特性位

运行时建管线状态之前，把着色器容器 `SFI0` 一段的特性位与设备能力逐位核对，缺一位时 `CreateComputePipelineState` 回 `E_INVALIDARG`，调用到不了驱动，驱动日志里没有对应的行；原因只出现在调试层消息里。`D3D12Core.dll` 里的两条校验串是 "Shader uses RWTexture2DMS*, writeable MSAA texture, but the device doesn't support it." 与 "Shader uses features that are part of shader model 6.7's optional advanced texture operations feature set that the device doesn't support."（本机 `C:\Windows\System32\D3D12Core.dll` 的字符串）。两位是 `D3D_SHADER_REQUIRES_ADVANCED_TEXTURE_OPS`（`0x20000000`）与 `D3D_SHADER_REQUIRES_WRITEABLE_MSAA_TEXTURES`（`0x40000000`）[SDK: um/d3d12shader.h:206-207]。

dxc 给写 `RWTexture2DMS` 的 `TextureStoreSample` 同时置这两位：dxc 1.8.2502 与 1.9.0.5512 编 `ms.sample[s][xy] = v` 与 `ms[xy] = v` 都要求两位，只读与原子访问只要求可写多重采样纹理一位（本机实测）。dxc 的 DXIL 文档只把采样比较、原始收集与可变偏移列为高级纹理操作 [参考: ext-src/DirectXShaderCompiler-docs/docs/DXIL.rst:558-559]，与编译器的实际输出不同，以编译器的输出为准。因此 `WriteableMSAATexturesSupported` 以 `AdvancedTextureOpsSupported` 为前提：后者为假时前者也回答假，并写一次原因 `Type=1079 WriteableMSAATexturesSupported=FALSE: AdvancedTextureOpsSupported is answered FALSE, ...`。只把前者回答为真时，应用按能力位写多重采样纹理，建管线状态一律被拒，看到的支持与实际不符。条件与原因行见 [SM 6.7](../sm67/reference.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判定做成 header-only 纯函数 | 适配器与设备两处要用同一份判定，两处各写一份会出现“列表报告 6.4、翻译按 6.6 选择选项”一类的矛盾 | 两处各写一份判定，或让能力回答读设备对象 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9785] |
| 6.2 一级不检查 `denormBehaviorIndependence` | DXIL 仅控制 FP32 的反规格化，D3D12 仅会请求两种组合，硬件都能提供；PanVK 报告 `NONE` 是为了阻止 Vulkan 应用请求第三种 | 按 vkd3d-proton 要求它不是 `NONE`（本驱动会停在 6.1） | 见本文“6.2 一级不检查 denormBehaviorIndependence”一节 |
| 适配器按架构号查表，设备按启用的特性 | 能力是适配器查询，回答时可能没有设备；架构号决定 PanVK 的报告，表值等于 PanVK 实际报告由单测核对 | 能力回答读设备对象（查询时可能没有设备） | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9785] |
| 适配器一侧的规则收在一个函数里，能力回答与建设备的核对共用 | 两处各写一份规则时，改一处会让核对与运行时收到的回答不一致 | 能力回答与建设备各写一份 | 本模块的选择 |
| 两处结果不同时仅写原因，不让建设备失败 | 判定仅影响报告的模型与翻译选项，失败会让整个设备不可用 | 在建设备时拒绝 | [推断] |
| 没有硬件事实时按 6.0 回答 | 本前端编出函数表的三个架构都满足 6.0 一级的全部条件；架构不明时无法按表判更高的档位 | 按 5.1 回答，或按最高一档回答（无依据） | [推断] |
| 三个架构共用一份表值，仅子组阶段按架构分开 | 判定项在架构 9 以上没有分支，波宽一律 16，计算导数与 6.8 的条件从架构 10 起都为真；子组阶段随几何链是否可用而不同，表值须与 PanVK 的报告逐字段相等 | 每个架构各写一份相同的表 | `panvk_vX_physical_device.c` 的按架构分支 |
| 列表由判定生成，不写死 | 最高一档变化时列表随之变化，运行时的三条核对始终满足 | 写死 5.1 与 6.0 两项 | 见本文“由最高一档列出 1012”一节 |
| 6.6～6.9 的条件按 vkd3d-proton 与提案 0044 写全 | 判定是纯函数，内部设备启用计算导数、四元组控制与 `maintenance9` 后由同一份代码往上判；内部设备启用 `longVector` 后 6.9 一级由同一份代码判出 | 仅写到 6.5，或把 6.9 的条件留空 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9888-9985]；[参考: ext-src/ms-hlsl-specs-sm69/0044-sm69-required-features.md:18-22] |
| 6.9 正式版的常量写在本地规则头 | 编译用的 WDK 10.0.26100 只有实验版 `0x00060090`，列表要写正式版 `0x00060095` | 只写实验版，或不列 6.9 | [SDK: um/d3d12umddi.h:3510] |
| 适配器按 DDI 构建号截断，设备一侧不截 | 6.9 正式版要求 0118 的接口版本；翻译与设备型号不依赖构建号 | 设备一侧也截断，或构建号不足时让建设备失败 | 见[着色器模型 6.9](../sm69/design.md) |
| 1004 中运行时要求 6.6 的字段在报出的最高档低于 6.6 时报假 | 运行时在核心级与 `11_0` 上核对字段与最高档，组共享 64 位原子在 6.5 报真会使建设备失败；启用 Vulkan 特性与对运行时报告能力是两件事 | 仅看 `shaderSharedInt64Atomics` 报真，或把最高档提升到 GPU 达不到的 6.6 | x64 `D3D12Core.dll` 10.0.26100.9549 的反汇编，见本文"运行时一致性核对与诊断开关" |
| 1006 的重心坐标按适配器硬件事实与几何开关回答，建设备后与设备的这一项核对 | 能力回答是纯函数、取不到设备对象；模拟只在几何链可用时成立，架构号与开关是纯函数能取得的判据 | 按设备能力回答；条件不满足时也报真 | `d3d12_caps_barycentrics_for_adapter`；见[SM 6.1～6.4 其它](../sm61-64/design.md) |
