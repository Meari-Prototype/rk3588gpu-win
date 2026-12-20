# 着色器模型报告的参考

上级：[着色器模型报告](README.md)。判定的条件与次序见 [design.md](design.md)；单测与上板核对项见 [testing.md](testing.md)。

## 1012 的列表

能力类型是 `D3D12DDICAPS_TYPE_0011_SHADER_MODELS`，取值 1012 [SDK: um/d3d12umddi.h:108]。名字里的 `0011` 是 DDI 版本号，不是类型号；日志行写 `Type=1012`。

答复的结构是 `D3D12DDI_D3D12_SHADER_MODELS_DATA_0011`：两个指针，一个指向个数，一个指向数组 [SDK: um/d3d12umddi.h:3503-3507]。本驱动列 5.1 与 6.0～6.9 十一项，取值是 `D3D12DDI_SHADER_MODEL` 的 `*_RELEASE_*` 一档（例如 `D3D12DDI_SHADER_MODEL_6_5_RELEASE_0071`），不是 API 的 `D3D_SHADER_MODEL_6_5`，也不是同一行上面的 `*_EXPERIMENTAL_*`。第十一项是本地常量 `D3D12_SM_6_9_RELEASE_0118`（`0x00060095`），只在最高档判到 6.9 且满足 DDI 构建号时写；DDI 构建号不到 118 或判定停在 6.8 时列十项。

| 次序 | 取值 | 型号 |
|---|---|---|
| 1 | `D3D12DDI_SHADER_MODEL_5_1_RELEASE_0011` | 5.1 |
| 2 | `D3D12DDI_SHADER_MODEL_6_0_RELEASE_0011` | 6.0 |
| 3 | `D3D12DDI_SHADER_MODEL_6_1_RELEASE_0033` | 6.1 |
| 4 | `D3D12DDI_SHADER_MODEL_6_2_RELEASE_0042` | 6.2 |
| 5 | `D3D12DDI_SHADER_MODEL_6_3_RELEASE_0054` | 6.3 |
| 6 | `D3D12DDI_SHADER_MODEL_6_4_RELEASE_0062` | 6.4 |
| 7 | `D3D12DDI_SHADER_MODEL_6_5_RELEASE_0071` | 6.5 |
| 8 | `D3D12DDI_SHADER_MODEL_6_6_RELEASE_0082` | 6.6 |
| 9 | `D3D12DDI_SHADER_MODEL_6_7_RELEASE_0093` | 6.7 |
| 10 | `D3D12DDI_SHADER_MODEL_6_8_RELEASE_0108` | 6.8 |
| 11 | `D3D12_SM_6_9_RELEASE_0118`（`0x00060095`） | 6.9；只在最高档判到 6.9 时写 |

- 最高一档按适配器的硬件事实判定（`d3d12_sm_rules_for_adapter`），判定后再按本驱动报告的 DDI 构建号截断，不读设备对象。
- 先返回个数，再按调用方给出的容量填数组；容量不足时仅写前几项，个数仍返回全部。
- 个数指针为空时返回 `E_INVALIDARG` 并写一行原因。
- 没有硬件事实或架构号不在 10、12、13 里时，列表是前两项（5.1 与 6.0），并写一行原因。

## 1004 的逐字段取值

能力类型是 `D3D12DDICAPS_TYPE_SHADER`，取值 1004。答复按 `DataSize` 识别版本：共同字段按最小的 `D3D12DDI_SHADER_CAPS_0003` 写，波宽按 `_0012` 写，64 位整数按 `_0015` 写，原生 16 位按 `_0042` 写，`_0082` 起的四项按 `_0082` 写，描述符堆资源的 64 位原子按 `_0084` 写；各版结构里没有的字段不写，结构之后的字节不动 [SDK: um/d3d12umddi.h:10516-10534]。下表的"表值"指适配器一侧按 GPU 架构号取的表值与判定结果，不是设备上启用的特性。

| 字段 | 取值 | 依据 |
|---|---|---|
| `MinPrecision` | 16 位 | Mali 支持 16 位浮点最低精度；与 D3D11 驱动对同一颗 GPU 的回答一致 |
| `Doubles`（`_0015` 起名为 `DoubleOps`） | 假 | Mali-G610 没有 FP64 单元，清零得到 |
| `ShaderSpecifiedStencilRef` | 真 | 像素系统值经 `FragStencilRefEXT` 进 Mali 二进制，与图形管线状态的判定读同一个查询 |
| `TypedUAVLoadAdditionalFormats` | 真 | 功能等级 12.0 要求这一项 |
| `ROVs` | 假 | 清零得到 |
| `WaveOps`、`WaveLaneCountMin`、`WaveLaneCountMax`、`TotalLaneCount` | 真、16、16、核数乘 16 | 见[波操作扩展](../wave-ext/reference.md) |
| `Int64Ops` | 真 | PanVK 报告 `shaderInt64`，翻译库把 64 位整数的加、乘与移位译成 SPIR-V 的 64 位指令 |
| `Native16BitOps` | 判定不低于 6.2，且表值的 `shaderFloat16`、`shaderInt16`、`storageBuffer16BitAccess` 都为真时为真；本驱动为真 | 三项同时为真是翻译库打开原生 16 位选项的条件，见[16 位与 64 位运算](../int64-fp16/design.md)；运行时要求最高档不低于 6.2 |
| `AtomicInt64OnTypedResource` | 表值的 `shaderImageInt64Atomics` 为真且报出的最高档不低于 6.6 时为真；本驱动为真 | 运行时对这一位按 6.6 的最低档核对，见[运行时对能力的查询](../../loading/caps/platform.md)；编译路径见[16 位与 64 位运算](../int64-fp16/design.md) |
| `AtomicInt64OnGroupShared` | GPU 的 `shaderSharedInt64Atomics` 为真且报出的最高档不低于 6.6 时为真；本驱动为真 | 运行时在最高档低于 6.6 而本字段为真时以 `0x887A0020` 终止建设备，见[运行时对能力的查询](../../loading/caps/platform.md)。vkd3d-proton 仅看同一 Vulkan 特性，是因为它不经过 `D3D12Core.dll` 的这条核对 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9500-9509] |
| `DerivativesInMeshAndAmplificationShaders` | 网格层级为 10、最高档不低于 6.6 且 PanVK 报 `meshAndTaskShaderDerivatives` 时为真；网格特性可用的适配器上为真，其余为假并写一次原因 | 网格与放大两段已实现，两段都能用导数；6.6 是运行时建设备的核对要求，见[网格与放大着色器](../../advanced/mesh-shaders/reference.md) |
| `WaveMMATier` | `D3D12DDI_WAVE_MMA_TIER_NOT_SUPPORTED`（0），写一次原因 | Mali 没有波矩阵乘指令，翻译库不生成 WaveMatrix |
| `AtomicInt64OnDescriptorHeapResource` | 最高档不低于 6.6 且表值的 `shaderBufferInt64Atomics` 为真时为真；本驱动为真。`minStorageBufferOffsetAlignment <= 16` 由 4 字节的 `SSBO_ALIGNMENT` 恒满足 | 这是着色器模型 6.6 的可选能力，见[16 位与 64 位运算](../int64-fp16/design.md)；运行时对这一位同样按 6.6 的最低档核对，见[运行时对能力的查询](../../loading/caps/platform.md) |

1004 的回答函数在填完之后另做一次 6.9 的必需能力自检：报出的最高档为 6.9 时，`Native16BitOps`、`WaveOps` 与 `Int64Ops` 三项必须为真。缺一项时写一行原因、不改回答。依据是提案 0044 把这三项列为 6.9 的必需特性 [参考: ext-src/ms-hlsl-specs-sm69/0044-sm69-required-features.md:18-22]。本驱动三项都为真，缺省运行里这一行不出现。

## 与着色器模型有关的选项字段

下表列其余能力类型里与着色器模型有关的字段。1079 与 1091 的字段按判定、表值与启用特性回答，为假的一项写一次原因；其余各项由回答函数清零得到，没有单独的原因行。

| 能力类型 | 结构与版本 | 字段 | 回答 | 依据 |
|---|---|---|---|---|
| 1006 | `D3D12DDI_D3D12_OPTIONS_DATA_0033` 起 [SDK: um/d3d12umddi.h:6393-6394] | `ViewInstancingTier` | 0（不支持） | 视图号是 6.1 的可选特性，见 [SM 6.1～6.4 其它](../sm61-64/design.md) |
| 1006 | 同上 | `BarycentricsSupported` | 架构 10、12、13、`RK_VK_GS` 不为 `"0"` 且报出的最高档不低于 6.1 时为真；否则为假并写一行原因 | 重心坐标由几何链模拟，条件与原因行见 [SM 6.1～6.4 其它](../sm61-64/reference.md) |
| 1006 | `_0054` 起 [SDK: um/d3d12umddi.h:7710] | `RaytracingTier` | 0（不支持） | 本驱动没有光线追踪 |
| 1006 | `_0062` 起 [SDK: um/d3d12umddi.h:8484] | `VariableShadingRateTier` | 0（不支持） | 变量速率着色是 6.4 的可选特性 |
| 1006 | `_0073` 起 [SDK: um/d3d12umddi.h:9392] | `MeshShaderTier` | 架构号 10、两个开关打开且最高档不低于 6.5 时为 10，其余为 0 | 网格与放大两段已实现；取值与判定见[网格与放大着色器](../../advanced/mesh-shaders/reference.md) |
| 1006 | `_0073` 起 [SDK: um/d3d12umddi.h:9393] | `SamplerFeedbackTier` | 90（`TIER_0_9`）；含这一字段的 `_0073`（100 字节）与 `_0089`（124 字节）版写，`_0025`（32 字节）没有这一字段，不写 | 后端报 `shaderInt64` 且最高着色器模型不低于 6.5 时报 90，否则报 0 并写一行原因；层级 1.0 的其余要求未实现，见[采样器反馈的设计](../../advanced/sampler-feedback/design.md) |
| 1075 | `D3D12DDI_WAVE_MMA_DATA_0103` | `Supported` | 假 | 波矩阵乘不支持，与 1004 的 `WaveMMATier` 一致 |
| 1079 | `D3D12DDI_OPTIONS_DATA_0093` [SDK: um/d3d12umddi.h:11255-11259] | `AdvancedTextureOpsSupported`、`WriteableMSAATexturesSupported` | 两项都真 | 最高档不低于 6.7 时才可能为真；高级纹理操作还要求 `maintenance8` 与 1077 的可转换格式（现回答真），可写多重采样纹理还要求存储图像的采样数覆盖彩色图像的采样数与高级纹理操作为真，见 [SM 6.7](../sm67/reference.md) |
| 1091 | `D3D12DDI_SHADER_MODEL_6_8_OPTIONS_0110` [SDK: um/d3d12umddi.h:13673-13679] | `SampleCmpGradientAndBiasSupported`、`ExtendedCommandInfoSupported` | 两项都真 | 最高档不低于 6.8 时 `ExtendedCommandInfoSupported` 为真；扩展的比较采样另要求 1079 的高级纹理操作，两项现都满足，见 [SM 6.6～6.8 其它](../sm66-68/reference.md) |

## 诊断开关

| 开关 | 取值与缺省 | 对回答的作用 |
|---|---|---|
| `RK_D3D12_SM_MAX` | `6_0`～`6_9`；未设或空串不截断 | 1012 列表与 1004 的两项共用向下截断后的最高档；高于判定结果时不起作用 |
| `RK_D3D12_SM_FALSE` | 逗号分隔的 `Native16BitOps`、`AtomicInt64OnTypedResource`、`AtomicInt64OnGroupShared`，或 `all`；缺省无 | 列出的 1004 字段回答假 |
| `RK_D3D12_SM_TRUE` | 取值同上；缺省无 | 列出的字段只按 GPU 支持回答，不看运行时最低档；与 `SM_FALSE` 同名时假优先 |

三个开关在 `OpenAdapter12` 放行之后读一次，只改报告给运行时的回答，不改建设备时的判定与翻译选项。字段名大小写敏感，不去空格；未知段写原因，已知段仍生效。完整的开关规则见[能力回答的参考](../../loading/caps/reference.md)。

## 日志行

能力回答一侧（`d3d12_caps.c`）：

| 触发 | 日志行原文 |
|---|---|
| 适配器按表值判定，停在某一条 | `pfnGetCaps: shader model capped at <x.y>: <条件名> is false`，例如 `pfnGetCaps: shader model capped at 6.8: longVector is false`（本驱动的表值判到 6.9，缺省运行里不写这一行） |
| 没有硬件事实 | `pfnGetCaps: shader model capped at 6.0: the adapter private info carries no GPU id (old kernel driver, or the device has not started), the GPU architecture is unknown, answered shader model 5.1 and 6.0 only` |
| 架构号没有表值 | `pfnGetCaps: shader model capped at 6.0: GPU id 0x<GPU 号> is architecture <n>, which has no function table in this frontend (only 10, 12 and 13 are built), answered shader model 5.1 and 6.0 only` |
| 1012 的回答行 | `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8,6_9 count=11`（判定停在某一条时列到那一档并在末尾写 `capped_by=<条件名>`，例如 `…,6_8 count=10 capped_by=longVector`；诊断开关截断时 `capped_by=RK_D3D12_SM_MAX`，DDI 构建号截断时 `capped_by=DDI build 0118`） |
| 1006 的重心坐标回答真 | `pfnGetCaps: Type=1006 BarycentricsSupported=TRUE: GPU id 0x<GPU 号> is arch <架构号>, RK_VK_GS is not "0" and the reported shader model is at least 6.1, PanVK reports VK_KHR_fragment_shader_barycentric and the internal device enables fragmentShaderBarycentric; barycentrics are computed through the geometry chain` |
| 1006 的重心坐标回答假 | 按依据四种：`...=FALSE: the adapter private info carries no GPU id (hw.valid=0), the GPU architecture is unknown, PanVK reports barycentrics on arch 10, 12 and 13 with geometry shaders on`、`...=FALSE: GPU id 0x<GPU 号> is arch <架构号>, PanVK reports barycentrics on arch 10, 12 and 13 only`、`...=FALSE: RK_VK_GS=0 turns off geometry shaders and with them the barycentric emulation in PanVK`、`...=FALSE: the reported shader model <x.y> is below 6.1, barycentrics need shader model 6.1` |
| 建设备后重心坐标两侧不同 | `pfnCreateDevice: the device reports fragmentShaderBarycentric=<0 或 1>, the adapter answered BarycentricsSupported=<0 或 1> (arch <架构号>, <来历>); the runtime already uses the adapter answer` |
| DDI 构建号截断 | `pfnGetCaps: shader model capped at 6.8: D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118 needs DDI build 0118, this driver reports DDI build <n>` |
| 1012 的个数指针为空 | `pfnGetCaps: invalid argument: Type=1012 pNumShaderModelsSupported is NULL, return E_INVALIDARG (0x80070057)` |
| 1004 的回答行（`_0084` 版） | `pfnGetCaps: Type=1004 DataSize=64 answer=MinPrecision=16_BIT StencilRef=TRUE TypedUAVLoad=TRUE WaveOps=TRUE Int64Ops=TRUE wave_min=16 wave_max=16 lanes=64 Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE` |
| 1004 的类型化资源 64 位原子（`_0082` 版起，GPU 不支持） | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: the GPU does not support 64-bit atomics on storage images and texel buffers, the table value of shaderImageInt64Atomics is false` |
| GPU 支持类型化资源原子但最高档低于 6.6，未被开关改写 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: the GPU supports 64-bit atomics on typed resources (shaderImageInt64Atomics), but the D3D12 runtime requires shader model 6.6 for this field and fails device creation with 0x887a0020 otherwise; the shader model is <x.y>` |
| 1004 的网格导数（`_0082` 版起，网格层级为 0 或最高档低于 6.6） | `pfnGetCaps: Type=1004 DerivativesInMeshAndAmplificationShaders=FALSE: <依据> (GPU id 0x<号> arch <号>, shader model <x.y>)`，依据串按网格层级为 0 的原因或 6.6 门槛取，见[网格与放大着色器](../../advanced/mesh-shaders/reference.md) |
| 1004 的波矩阵乘（`_0082` 版起） | `pfnGetCaps: Type=1004 WaveMMATier=NOT_SUPPORTED (0): the translator does not generate WaveMatrix instructions` |
| 1004 的描述符堆资源 64 位原子（`_0084` 版，最高档低于 6.6） | `pfnGetCaps: Type=1004 AtomicInt64OnDescriptorHeapResource=FALSE: 64-bit atomics on descriptor heap resources are an optional shader model 6.6 feature, the shader model is <x.y>` |
| 1004 的描述符堆资源 64 位原子（`_0084` 版，GPU 不支持缓冲区 64 位原子） | `pfnGetCaps: Type=1004 AtomicInt64OnDescriptorHeapResource=FALSE: the GPU does not support 64-bit atomics on buffers, the table value of shaderBufferInt64Atomics is false` |
| 最高档开关取值无法识别 | `caps switch: RK_D3D12_SM_MAX="<原文>": unknown value, no cap (accepted: 6_0, 6_1, 6_2, 6_3, 6_4, 6_5, 6_6, 6_7, 6_8, 6_9)` |
| 1004 缺 6.9 的必需能力 | `pfnGetCaps: Type=1004 answer with shader model 6.9 lacks <字段名>, which shader model 6.9 requires (Native16BitShaderOpsSupported, WaveOps and Int64ShaderOps are required from 6.9)` |
| 强制置假的列表有未知段 | `caps switch: RK_D3D12_SM_FALSE="<原文>": unknown field name, the known names are applied (accepted: Native16BitOps, AtomicInt64OnGroupShared, AtomicInt64OnTypedResource, all)` |
| 强制置真的列表有未知段 | `caps switch: RK_D3D12_SM_TRUE="<原文>": unknown field name, the known names are applied (accepted: Native16BitOps, AtomicInt64OnGroupShared, AtomicInt64OnTypedResource, all)` |
| 最高档开关生效，每次打开适配器一行 | `caps switch: RK_D3D12_SM_MAX=<原文> is a diagnostic switch: the shader model list (1012) stops at <x.y> at most and the 1004 fields follow it` |
| 强制置假开关生效，每次打开适配器一行 | `caps switch: RK_D3D12_SM_FALSE=<原文> is a diagnostic switch: 1004 answers FALSE for <字段名，空格分隔>` |
| 强制置真开关生效，每次打开适配器一行 | `caps switch: RK_D3D12_SM_TRUE=<原文> is a diagnostic switch: 1004 answers <字段名，空格分隔> by GPU support alone, ignoring the shader model the D3D12 runtime requires` |
| 两个开关列出同一字段，假优先 | `caps switch: RK_D3D12_SM_TRUE and RK_D3D12_SM_FALSE both name <字段名>: answered FALSE` |
| 最高档被开关向下截断 | `pfnGetCaps: shader model capped at <x.y> by RK_D3D12_SM_MAX (the GPU table allows <a.b>)` |
| GPU 支持组共享原子但最高档低于 6.6，未被开关改写 | `pfnGetCaps: Type=1004 AtomicInt64OnGroupShared=FALSE: the GPU supports 64-bit atomics on group shared memory (shaderSharedInt64Atomics), but the D3D12 runtime requires shader model 6.6 for this field and fails device creation with 0x887a0020 otherwise; the shader model is <x.y>` |
| GPU 支持的字段被开关强制置假 | `pfnGetCaps: Type=1004 <字段名>=FALSE: forced by RK_D3D12_SM_FALSE` |
| 开关强制置真且最高档不够 | `pfnGetCaps: Type=1004 <字段名>=TRUE: forced by RK_D3D12_SM_TRUE, the shader model is <x.y> (the D3D12 runtime requires <c.d> for this field)` |
| 1004 自检不满足运行时一致性核对 | `pfnGetCaps: Type=1004 answer with shader model <x.y> does not pass the D3D12 runtime check: <校验串原文>; the runtime fails device creation with DXGI_ERROR_DRIVER_INTERNAL_ERROR (0x887a0020)` |

- 1004 的回答行在 `_0042` 版起包含 `Native16BitOps`，在 `_0082` 版起再包含 `AtomicInt64OnTypedResource` 与 `AtomicInt64OnGroupShared`，在 `_0084` 版起再包含 `AtomicInt64OnDescriptorHeapResource`；更早的版本不包含这些项。
- 型号在原因行里写点号形式（`6.8`），在 1012 的回答行里写下划线形式（`6_8`）。
- 上表除注明"每次打开适配器一行"的三条诊断提示外，其余各行都仅写第一次，此后仅计数；强制置真与置假按字段分别只写第一次。

建设备一侧（`d3d12_device.c`）：

| 触发 | 日志行原文 |
|---|---|
| 设备建成，判定停在某一条 | `pfnCreateDevice: shader model <x.y> (capped by <条件名>)`，例如内部设备没有启用 `longVector` 时为 `pfnCreateDevice: shader model 6.8 (capped by longVector)` |
| 设备建成，所有条件都满足 | `pfnCreateDevice: shader model 6.9 (no condition unmet)`（本驱动的缺省结果） |
| 设备上的结果与适配器回答不同 | `pfnCreateDevice: the shader model on the device is <设备上的型号>, the adapter answered <适配器的型号> (<来历>); the device keeps its own answer` |
| 后端没有提供着色器能力 | `pfnCreateDevice: the backend did not report the shader capabilities of the internal device (dev <地址>, logical device <地址>, shader_caps entry returned false), the device answers shader model 6.0 and the translation options keep their defaults`（后端表没有这一项时写 `shader_caps entry is not set`） |

"与适配器回答不同"一行的 `<来历>` 有三种写法，与适配器一侧的三种依据对应：

| 依据 | `<来历>` 原文 |
|---|---|
| 按表值判定 | `adapter gpu_id=0x<GPU 号> is arch <n>, the adapter table is capped by <条件名>`（全部满足时条件名写 `no condition`） |
| 没有硬件事实 | `adapter <地址> hw.valid=0: the adapter private info carries no GPU id, the adapter answers 6.0` |
| 架构号没有表值 | `adapter gpu_id=0x<GPU 号> is arch <n>, which has no shader model table, the adapter answers 6.0` |

- 建成行每建一台设备写一次；"与适配器回答不同"与"后端没有提供着色器能力"两行同一进程仅写第一次。
- PanVK 一侧的入口 `panvk_d3d12_internal_shader_caps` 在设备或输出为空时写 `panvk_d3d12: shader capabilities: device is <NULL|valid>, out is <NULL|valid>`，同一进程仅写第一次。

## 电脑上的检查

单测 `D12-SM6-CAPS (rules)`（`src/panfrost/d3d12/tests/d3d12_sm_rules_test.c`）核判定、列表与适配器一侧的规则；`D12-LOAD-CAPS`（`tests/d3d12_caps_test.c`）核 1012 与 1004 的回答；`D12-LOAD-DEV`（`tests/d3d12_device_test.c`）核建设备时的判定、建成行、不一致行与取不到能力的路径。覆盖范围见 [testing.md](testing.md)。
