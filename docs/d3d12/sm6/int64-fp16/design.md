# 16 位与 64 位运算的设计

本文件写原生 16 位、64 位整数与 64 位原子的取值规则与理由。字段与日志行见 [reference.md](reference.md)，单测与上板核对项见 [testing.md](testing.md)。

## 原生 16 位

原生 16 位影响两处：1004 的 `Native16BitOps` 与翻译选项 `DXIL_SPV_OPTION_MIN_PRECISION_NATIVE_16BIT`。两处的条件是同一组三项特性，取值来源不同。

| 项 | 来源 | 条件 | 本驱动 |
|---|---|---|---|
| `Native16BitOps` | 适配器一侧的表值与判定（`caps_shader`） | 判定的最高一档不低于 6.2，且表值的 `shaderFloat16`、`shaderInt16`、`storageBuffer16BitAccess` 都为真 | 真 |
| 翻译选项 `MIN_PRECISION_NATIVE_16BIT` | 设备对象上的能力结构（`add_common_options`） | 内部设备启用了 `shaderFloat16`、`shaderInt16` 与 `storageBuffer16BitAccess` | 打开 |

- 下限取 6.2：原生 16 位类型是 SM 6.2 引入的（`-enable-16bit-types`）。`shaderInt16` 在 6.0 一级已经要求，另两项决定翻译库能否把 16 位类型保持为 16 位。
- 三项缺一时不打开选项：Vulkan 里没有启用的特性不得按用法使用，翻译库把 `min16float` 与 `min16int` 放宽到 32 位。当能力位报告为真而翻译放宽到 32 位时，着色器的 16 位运算不合 D3D12 的语义，因此能力位与选项按同一组特性判断。
- 表值来自 PanVK 物理设备的报告，内部设备按同一份报告取交集启用，因此两处的输入一致。设备一侧某一项没有启用时，物理设备的报告里也没有它，表值随架构号与之一致；表值等于 PanVK 实际报告由单测核对。
- 能力不够时不打开选项，也不写原因：这是正常的路径。

## 64 位整数

1004 的 `Int64Ops` 报告为真。PanVK 报告 `shaderInt64`，内部设备启用它，翻译库把 64 位整数的加、乘与移位译成 SPIR-V 的 64 位整数指令。这一项不受着色器模型的档位影响。

## 组共享的 64 位原子

PanVK 在架构 9 及以上报告 `shaderSharedInt64Atomics`，内部设备同样启用这一项，这部分不变。1004 的 `AtomicInt64OnGroupShared` 还必须满足运行时的一致性规则：GPU 支持这一特性，且报出的最高档不低于 6.6 时才报告真；本驱动按架构 10 的表值判到 6.9，因此报告真。最高档被截到 6.6 以下时报告假并写一次原因。

运行时在 1005 之后核对这一位，最高档低于 6.6 而它为真时以 `0x887A0020` 终止建设备，校验串原文是 "Drivers that expose AtomicInt64OnTypedResource, AtomicInt64OnGroupShared, AtomicInt64OnDescriptorHeapResource, DerivativesInMeshAndAmplificationShaders or WaveMMATier must expose shader model 6.6."（x64 `D3D12Core.dll` 10.0.26100.9549 反汇编，见[运行时对能力的查询](../../loading/caps/platform.md)）。这三个 64 位原子能力位都是 SM 6.6 的可选能力 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_Int64_and_Float_Atomics.md:558-563]。

vkd3d-proton 填 `AtomicInt64OnGroupSharedSupported` 仅依据 `shaderSharedInt64Atomics`，不看最高档 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9500-9509]；它自己代替运行时，不经过 `D3D12Core.dll` 的这条核对，不能照本移植到本 DDI 驱动。判定升到 6.6 时，同一个 Vulkan 特性仍作为本字段报真的硬件条件。

## 类型化资源的 64 位原子

1004 的 `AtomicInt64OnTypedResource` 在表值的 `shaderImageInt64Atomics` 为真、且报出的最高档不低于 6.6 时报告真（`d3d12_sm_answer_typed_int64`）。PanVK 在第 9 代起报告这一特性，内部设备启用它，本驱动判到 6.9，因此报告真。vkd3d-proton 同样按这一特性填 `AtomicInt64OnTypedResourceSupported` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9503-9506]；它另要求的 `minStorageBufferOffsetAlignment` 不大于 16 作用在缓冲上，本驱动恒满足（见下面"描述符堆资源的 64 位原子"）。

- 这一位与组共享一位同受运行时 6.6 校验串的约束：最高档低于 6.6 时报告假，并写一行原因。
- D3D12 规定这类资源的格式是 `R32G32_UINT`，翻译库把它声明成 `R64ui` 的存储图像或存储纹素缓冲，PanVK 按着色器里的格式降成 64 位原子。前端仍按 `R32G32_UINT` 写描述符，不另建 R64 视图：两种格式在 Mali 上是同一个硬件格式 `RG32UI`，纹素步长都是 8 字节；带 UAV 标志的资源带存储用途，不选 AFBC。编译路径与两项前提的核实见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/design.md)（`UMC-CC-SM6`）。
- 诊断位 `AtomicInt64OnTypedResource` 可写进 `RK_D3D12_SM_FALSE` 或 `RK_D3D12_SM_TRUE`，规则与另两项相同：强制置真仅绕过最高档，不能把 GPU 不支持的字段置真；同名时假优先。
- 为假或被开关改写时按四类各写一行原因：GPU 不支持、最高档低于 6.6、强制置假、强制置真且最高档低于 6.6。原文见 [reference.md](reference.md)。

## 描述符堆资源的 64 位原子

1004 的 `AtomicInt64OnDescriptorHeapResource`（`_0084` 版起）在表值的 `shaderBufferInt64Atomics` 为真、且报出的最高档不低于 6.6 时报告真；本驱动判到 6.9，因此报告真。这一位是 SM 6.6 的可选能力，最高档低于 6.6 时报告假并写一次原因。

vkd3d-proton 按 `shaderBufferInt64Atomics` 且 `minStorageBufferOffsetAlignment` 不大于 16 填这一位 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9532-9534]。PanVK 报告并由内部设备启用 `shaderBufferInt64Atomics`；翻译库按 4 字节对齐发存储缓冲，PanVK 报告 4，对齐一条恒满足，不进判定。

## 6.6 的 64 位原子

6.6 一级要求 `shaderBufferInt64Atomics`。内部设备启用了这一项，这一条满足；6.6 一级的其余条件同样满足，6.7～6.9 各级的条件也全部满足，判定到 6.9（见[着色器模型报告](../sm-caps/design.md)）。

单测覆盖驱动一侧的处理路径：语料 `sm6_int64_atomic`（`cs_6_6`，原始缓冲上的 `InterlockedAdd64` 与 `InterlockedCompareExchange64`）与类型化资源的五份语料 `sm66_typed_i64_*` 经翻译与 PanVK 编出 Mali 二进制。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 原生 16 位的能力位与翻译选项按同一组三项特性判断 | 能力位报告为真而翻译放宽到 32 位时，16 位运算的语义不对 | 能力位仅依据档位，选项仅依据 `shaderFloat16` | 本文"原生 16 位"一节 |
| 能力不足时不打开选项、不写原因 | 能力不足是正常路径，每次翻译写一行会让日志被重复行占满 | 每次翻译写一行 | [推断] |
| `Native16BitOps` 要求判定不低于 6.2 | 原生 16 位类型是 6.2 的语法；更低的档位报告为真与所报告的模型矛盾 | 仅依据三项特性，不依据档位 | [参考: ext-src/DirectXShaderCompiler.wiki/Shader-Model-6.2.md] |
| 组共享的 64 位原子按 `shaderSharedInt64Atomics` 与最高档共同判断，低于 6.6 时报假 | 运行时在最高档低于 6.6 而字段为真时终止建设备；内部设备启用 Vulkan 特性不变 | 只看 Vulkan 特性报真，或把最高档提升到 GPU 达不到的 6.6 | x64 `D3D12Core.dll` 10.0.26100.9549 反汇编，见[运行时对能力的查询](../../loading/caps/platform.md)；[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9500-9509] |
| 类型化资源的 64 位原子按 `shaderImageInt64Atomics` 与最高档不低于 6.6 共同判断，描述符仍按 `R32G32_UINT` 写 | 与组共享一位同受运行时 6.6 的约束；Mali 上 `R32G32_UINT` 与 `R64_UINT` 是同一个硬件格式，着色器一侧由翻译库声明 `R64ui` | 只看 Vulkan 特性报真（最高档低于 6.6 时运行时终止建设备）；照 vkd3d-proton 给视图格式名单加 `R64_UINT` 别名（本驱动直接写 Mali 描述符，别名不起作用） | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9503-9506]；[参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:402-417] |
| 描述符堆资源的 64 位原子在最高档低于 6.6 时报告为假 | 这一位是 6.6 的可选能力，与低于 6.6 的最高档不相称 | 按 vkd3d-proton 的做法仅依据 `shaderBufferInt64Atomics` 报告为真 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9532-9534] |
| 6.6 的 64 位原子条件保留在判定里 | 判定是纯函数，条件与 vkd3d-proton 一致；启用计算导数后由同一份代码判 6.6 | 删去 6.6 一级的这一条 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9888-9914] |
