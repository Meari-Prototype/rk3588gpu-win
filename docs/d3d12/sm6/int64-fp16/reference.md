# 16 位与 64 位运算的参考

上级：[16 位与 64 位运算](README.md)。取值规则见 [design.md](design.md)，测试见 [testing.md](testing.md)。

## 翻译选项

| 选项 | 取值 | 打开条件 |
|---|---|---|
| `DXIL_SPV_OPTION_MIN_PRECISION_NATIVE_16BIT`（编号 16） | `enabled` 为真 | 设备能力结构的 `shader_float16`、`shader_int16`、`storage_buffer_16bit_access` 都为真 |

- 选项由 `add_common_options`（`d3d12_shader_dxil.c`）传入转换器，计算与图形两条路径共用。
- 能力结构经两个接收能力的翻译入口传入：`d3d12_shader_dxil_translate_caps`（计算）与 `d3d12_shader_dxil_translate_gfx_caps`（图形）。管线状态传设备对象上的一份（`d3d12_device_shader_caps`）。
- 能力结构为空（不接收能力的入口，包括 DXBC 转交的路径）或能力不足时，不加这个选项，也不写原因。

## 1004 的字段

| 字段 | 结构版本 | 取值 |
|---|---|---|
| `Int64Ops` | `_0015` 起 | 真 |
| `Native16BitOps` | `_0042` 起 | 判定不低于 6.2 且表值的三项特性都为真时为真；本驱动为真 |
| `AtomicInt64OnTypedResource` | `_0082` 起 | 表值的 `shaderImageInt64Atomics` 为真且最高档不低于 6.6 时为真；本驱动判到 6.9，因此为真 |
| `AtomicInt64OnGroupShared` | `_0082` 起 | GPU 的 `shaderSharedInt64Atomics` 为真且最高档不低于 6.6 时为真；本驱动判到 6.9，因此为真 |
| `AtomicInt64OnDescriptorHeapResource` | `_0084` | 表值的 `shaderBufferInt64Atomics` 为真且最高档不低于 6.6 时为真；本驱动为真 |

结构里没有某个字段的版本不写这个字段，结构之后的字节不动。

## 日志行

| 触发 | 日志行原文 |
|---|---|
| 1004 的回答行（`_0084` 版） | `pfnGetCaps: Type=1004 DataSize=64 answer=MinPrecision=16_BIT StencilRef=TRUE TypedUAVLoad=TRUE WaveOps=TRUE Int64Ops=TRUE wave_min=16 wave_max=16 lanes=64 Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE` |
| 类型化资源的 64 位原子，GPU 不支持（`_0082` 版起） | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: the GPU does not support 64-bit atomics on storage images and texel buffers, the table value of shaderImageInt64Atomics is false` |
| 类型化资源的 64 位原子在 6.6 以下报假 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: the GPU supports 64-bit atomics on typed resources (shaderImageInt64Atomics), but the D3D12 runtime requires shader model 6.6 for this field and fails device creation with 0x887a0020 otherwise; the shader model is <x.y>` |
| 诊断开关强制置假类型化资源一位 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=FALSE: forced by RK_D3D12_SM_FALSE` |
| 诊断开关强制置真类型化资源一位，最高档低于 6.6 | `pfnGetCaps: Type=1004 AtomicInt64OnTypedResource=TRUE: forced by RK_D3D12_SM_TRUE, the shader model is <x.y> (the D3D12 runtime requires 6.6 for this field)` |
| 组共享的 64 位原子在 6.6 以下报假 | `pfnGetCaps: Type=1004 AtomicInt64OnGroupShared=FALSE: the GPU supports 64-bit atomics on group shared memory (shaderSharedInt64Atomics), but the D3D12 runtime requires shader model 6.6 for this field and fails device creation with 0x887a0020 otherwise; the shader model is <x.y>` |
| 描述符堆资源的 64 位原子在 6.6 以下报假（`_0084` 版） | `pfnGetCaps: Type=1004 AtomicInt64OnDescriptorHeapResource=FALSE: 64-bit atomics on descriptor heap resources are an optional shader model 6.6 feature, the shader model is <x.y>` |
| 内部逻辑设备建成行里的相关项 | `shaderInt64=1, shaderInt16=1, shaderFloat16=1, shaderInt8=1, storageBuffer16BitAccess=1, uniformAndStorageBuffer16BitAccess=1, storageBuffer8BitAccess=1, uniformAndStorageBuffer8BitAccess=1, shaderBufferInt64Atomics=1, shaderSharedInt64Atomics=1, shaderImageInt64Atomics=1`（建成行 `enabled features:` 一段的一部分，按启用名单的次序写） |
| 物理设备没有报告某一项 | `panvk_d3d12: feature <特性名> is not reported by the physical device (false, or its extension is not reported), not enabled; the internal logical device is built without it` |

- 回答行在 `_0042` 版起包含 `Native16BitOps`，在 `_0082` 版起再包含 `AtomicInt64OnTypedResource` 与 `AtomicInt64OnGroupShared`，在 `_0084` 版起再包含 `AtomicInt64OnDescriptorHeapResource`。
- 原因行各仅写第一次，此后仅计数；按缺省输入，这些原因行都不出现。
- 建成行的启用特性一段，`=1` 表示启用，`=0` 表示物理设备没有报告而没有启用。

## 电脑上的检查

单测 `D12-DXIL-NIR`（`src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c`）核翻译选项，`D12-DXIL-HOOK`（`tests/d3d12_shader_compile_test.c`）核真后端上的编译，`D12-LOAD-CAPS`（`tests/d3d12_caps_test.c`）核 1004 的字段，`D12-PVK-DEV`（`tests/d3d12_panvk_device_test.c`）核启用特性与能力入口。覆盖范围见 [testing.md](testing.md)。
