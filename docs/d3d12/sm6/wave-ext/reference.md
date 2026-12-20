# 波操作扩展的参考

上级：[波操作扩展](README.md)。规则见 [design.md](design.md)，测试见 [testing.md](testing.md)。

## 翻译选项

| 选项 | 取值 |
|---|---|
| `DXIL_SPV_OPTION_SUBGROUP_PROPERTIES` | `minimum_size` 与 `maximum_size` 都是 16（`D3D12_SHADER_DXIL_SUBGROUP_SIZE`） |
| `DXIL_SPV_OPTION_SUBGROUP_PARTITIONED_NV` | 不设 |

子组属性选项由 `add_common_options`（`d3d12_shader_dxil.c`）恒设，计算与图形两条路径共用，不随设备能力变化。

## 波与四元组操作的 SPIR-V 能力

五份语料覆盖 D3D12 的波操作与四元组操作，每份按内部设备的缺省能力翻译、经能力检查、再经 PanVK 编成非空 Mali 二进制。各份声明的 `OpCapability` 与 `OpExtension` 如下，名字按原文：

| 语料 | `OpCapability` | `OpExtension` |
|---|---|---|
| 32 位元素类型（`sm6_wave_ops32`） | `Shader`、`GroupNonUniform`、`GroupNonUniformVote`、`GroupNonUniformArithmetic`、`GroupNonUniformBallot`、`GroupNonUniformShuffle`、`VulkanMemoryModel`、`PhysicalStorageBufferAddresses` | `SPV_KHR_physical_storage_buffer` |
| 16 位元素类型（`sm6_wave_ops16`） | 32 位一组，另加 `Float16`、`Int16`、`DenormPreserve` | 32 位一组，另加 `SPV_KHR_float_controls` |
| 64 位元素类型（`sm6_wave_ops64`） | 32 位一组，另加 `Int64` | 同 32 位一组 |
| 四元组，32 位与 16 位（`sm6_quad_ops`） | `Shader`、`Float16`、`Int16`、`GroupNonUniform`、`GroupNonUniformShuffle`、`GroupNonUniformQuad`、`DenormPreserve`、`ComputeDerivativeGroupQuadsKHR`、`VulkanMemoryModel`、`PhysicalStorageBufferAddresses` | `SPV_KHR_compute_shader_derivatives`、`SPV_KHR_float_controls`、`SPV_KHR_physical_storage_buffer` |
| 四元组，64 位（`sm6_quad_ops64`） | `Shader`、`Int64`、`GroupNonUniform`、`GroupNonUniformShuffle`、`GroupNonUniformQuad`、`ComputeDerivativeGroupQuadsKHR`、`VulkanMemoryModel`、`PhysicalStorageBufferAddresses` | `SPV_KHR_compute_shader_derivatives`、`SPV_KHR_physical_storage_buffer` |

- 变量下标的 `QuadReadLaneAt` 译成 `OpGroupNonUniformShuffle`：先按四元组基址加下标计算出线程号，再洗牌。常量下标的同一函数译成 `OpGroupNonUniformQuadBroadcast`。
- `WaveReadLaneAt` 的常量下标译成 `OpGroupNonUniformBroadcast`，变量下标译成 `OpGroupNonUniformShuffle`。
- 16 位元素类型没有位运算重载：`WaveActiveBitAnd`、`WaveActiveBitOr`、`WaveActiveBitXor` 与 `WaveMultiPrefixBitAnd`、`WaveMultiPrefixBitOr`、`WaveMultiPrefixBitXor` 按加宽后的 `uint` 计算，结果再截回 16 位。
- 双精度的波操作不在覆盖范围：适配器的 1004 回答 `DoublePrecisionFloatShaderOps` 为假，运行时不放行这类着色器。

## 1004 的波操作与波宽

| 字段 | 取值 |
|---|---|
| `WaveOps` | 真 |
| `WaveLaneCountMin` | 16 |
| `WaveLaneCountMax` | 16 |
| `TotalLaneCount` | 核数乘 16，本板 64（着色核掩码 `0x50005`，4 个核） |

没有硬件事实（读不到着色核掩码）时，`TotalLaneCount` 按一个核乘 16 回答，并写一行原因。

## 子组阶段的表值

| 架构 | `subgroup_stages` |
|---|---|
| 10 | `0x3f`：顶点、外壳、域、几何、片元、计算 |
| 12、13 | `0x30`：片元、计算 |

判定仅看片元与计算两位（`D3D12_SM_STAGES_REQUIRED`）。PanVK 一侧的取值条件与降级日志行见[着色器模型 6.x 编译缺口的参考](../../../umd-common/shader-compiler/sm6-gaps/reference.md)。

## 日志行

计算着色器的波大小被拒时，翻译入口写一行，管线状态再写一行：

| 触发 | 日志行原文 |
|---|---|
| 翻译入口拒绝 | `d3d12_shader_dxil_translate: wave size failed: dxil_spv_result=-6, hash=<着色器哈希>, reason=<原因>` |
| 管线状态返回 | `pfnCreatePipelineState: translate failed: <原因>, pipeline state <地址>, hComputeShader=<句柄>, hRootSignature=<句柄>, hash <着色器哈希>, translate <微秒> us, E_INVALIDARG (0x80070057) returned to the runtime` |

`<原因>` 的三种取值：

| 情况 | `<原因>` 原文 |
|---|---|
| 要求的波宽是一个值且不等于 16 | `compute shader requires wave size 32, the GPU runs a fixed wave size of 16` |
| 要求的波宽是一个不含 16 的区间 | `compute shader requires wave sizes <下限> to <上限>, the GPU runs a fixed wave size of 16` |
| 翻译库没有返回波大小区间 | `compute shader: the translation library returned no wave size range` |

- `dxil_spv_result=-6` 是 `DXIL_SPV_ERROR_INVALID_ARGUMENT`；区间查询失败时写翻译库返回的值。
- 翻译入口一行在同一原因第一次出现时写出，此后仅计数；管线状态一行同一进程仅写第一次翻译失败。

读不到着色核掩码时：

```
pfnGetCaps: Type=1004 TotalLaneCount=16: the adapter private info carries no shader core mask (old kernel driver, or the device has not started), answered one core times the wave width
```

## 探针首行

`d3d12probe.exe -sm6` 的首行包含与波操作有关的两项。本驱动预期 `wave_ops=1` 与 `lanes=16..16`。

下例是电脑上 WARP 实测的一行（`d3d12probe.exe -sm6 -warp`）：

```
D12P-SM6 a1 highest=6_8 wave_ops=1 lanes=4..4 native16=1 binding_tier=3 int64_atomic_groupshared=1 int64_atomic_typed=1 adv_tex=1 writeable_msaa=1 cmp_grad_bias=1 bary=1 ext_cmd_info=1 sm_hr=0x00000000 opt0_hr=0x00000000 opt1_hr=0x00000000 opt4_hr=0x00000000 opt9_hr=0x00000000 opt14_hr=0x00000000 opt21_hr=0x00000000
```

- 开发板上同一行的 `lanes` 是 16..16。`-sm6` 在开发板上建 `1_0_CORE` 设备，1006 在该等级回答 `ResourceBindingTier=2`，因此 `binding_tier=2`；1004 的 `AtomicInt64OnTypedResource` 仍回答假，因此 `int64_atomic_typed=0`。其余字段按当时的回答读。
- `wave_ops` 取 `D3D12_FEATURE_D3D12_OPTIONS1` 的 `WaveOps`。
- `lanes` 取同一结构的 `WaveLaneCountMin` 与 `WaveLaneCountMax`。
- 首行其余字段的含义见[探针：12_x](../../testing/probe-12x/README.md)。

## 电脑上的检查

单测 `D12-DXIL-NIR` 核波大小核对，`D12-DXIL-HOOK` 核真后端上 6.5 与 6.6 语料的编译，`D12-LOAD-CAPS` 核 1004 的波宽四项。覆盖范围见 [testing.md](testing.md)。
