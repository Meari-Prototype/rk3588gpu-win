# SM 6.6～6.8 其它的参考

上级：[SM 6.6～6.8 其它](README.md)。设计见 [design.md](design.md)；单测与探针见 [testing.md](testing.md)。

## 翻译选项

两个选项由 `add_common_options`（`d3d12_shader_dxil.c`）传入转换器，计算与图形两条路径共用。

| 选项 | 取值 | 条件 | 说明 |
|---|---|---|---|
| `DXIL_SPV_OPTION_COMPUTE_SHADER_DERIVATIVES` | `supports_nv` 假、`supports_khr` 取线性组能力 | 恒加 | 恒加的原因是 PanVK 没有 NV 扩展；KHR 扩展在 `PAN_ARCH >= 10` 报告，判定到 6.6 时能力为真 |
| `DXIL_SPV_OPTION_COMPUTE_SHADER_DERIVATIVES_QUAD` | `supports_quad` 真 | 设备能力结构里的四元组组导数为真 | 能力为假时不加，翻译库退回四元组读与显式梯度 |

`DXIL_SPV_OPTION_STRICT_HELPER_LANE_WAVE_OPS` 不设，翻译库的缺省值为真。`[WaveOpsIncludeHelperLanes]` 由着色器的属性设置执行方式，不经这个选项，见 [SM 6.7](../sm67/reference.md)。

## SPIR-V 能力与执行方式

| 着色 | 条件 | 产物 |
|---|---|---|
| 一维四元组的求导（`sm66_deriv_1d`） | 线性组真、四元组组真 | `OpExtension "SPV_KHR_compute_shader_derivatives"`、能力 `ComputeDerivativeGroupLinearKHR`、执行方式 `DerivativeGroupLinearKHR`；没有 `SPV_NV_compute_shader_derivatives` |
| 二维四元组的求导（`sm66_deriv_2d`） | 线性组真、四元组组真 | 能力 `ComputeDerivativeGroupQuadsKHR`、执行方式 `DerivativeGroupQuadsKHR`；工作组大小仍是 8x8x1 |
| 同上，四元组组假 | 线性组真、四元组组假 | 执行方式 `DerivativeGroupLinearKHR`，工作组大小改成 16x4x1：翻译库把 2x2 四元组派发合成为线性组（x 乘 2、y 除 2） |
| 同上，线性组假 | 两个能力都假 | 没有计算导数扩展与执行方式；求导改成 `GroupNonUniformQuad` 的四元组读 |
| 线程数乘积不是 4 的倍数（`sm66_deriv_odd`） | 线性组真 | 没有计算导数扩展与执行方式，按没有导数处理 |
| 打包与解包（`sm66_pack`） | — | 移位、按位或与饱和，不声明额外能力 |
| `IsHelperLane` 在计算着色器（`sm66_helper_cs`） | — | 常量 0，不声明额外能力 |
| 扩展的比较采样（`sm68_cmp`） | — | 带梯度与带偏置的显式 LOD 比较采样；运行时只在这两位能力为真时放行这一类着色器 |
| 比较采样，二维数组与立方体（`sm68_cmp_array`、`sm68_cmp_cube`） | `SampleCmpGradientAndBiasSupported` 为真 | `SampleCmpGrad` 带 `Grad`、`SampleCmpBias` 带 `Bias`；坐标四分量，数组层在第 3 分量；立方体的梯度在 NIR 上降成显式 LOD |
| 比较采样，带偏移（`sm68_cmp_offset`） | 同上 | 常量偏移用 `ConstOffset`，变量偏移用 `Offset` 且前有 `OpBitFieldSExtract ... 0 4` |
| 比较采样，带 `Clamp`（`sm68_cmp_clamp`） | 不成立 | 翻译库声明 `MinLod` 能力，能力检查拒绝并写原因；这一档归平铺资源层级 2，不进真后端用例 |
| 绘制起点（`sm68_start_vs`） | 内部设备启用 `shaderDrawParameters` | 顶点段声明 `DrawParameters` 能力，`SV_StartVertexLocation` 与 `SV_StartInstanceLocation` 译成 `BaseVertex` 与 `BaseInstance` |

- 一维四元组是通道 4m～4m+3：4m、4m+1 是第一行，4m+2、4m+3 是第二行。
- 二维四元组是 `(2i,2j)`、`(2i+1,2j)`、`(2i,2j+1)`、`(2i+1,2j+1)`。
- 粗导数在四元组内取同一个值，取哪一行（列）由实现决定，探针因此只核对四个通道相等且等于本四元组的某个细导数。

## 程序头

- 程序版本低 16 位写着色器模型：6.0 是 `0x0060`，6.9 是 `0x0069`。着色器创建入口接受 6.0～6.9，高于 6.9 与低于 6.0 的都以 `E_INVALIDARG` 拒绝。
- 拒绝行的原因串形如 `shader code: shader model <主>.<次> (low16=0x<值>) is outside 6.0 to 6.9, program_version=0x<值>`。
- 6.6～6.8 的语法不在程序头整份丢弃：`[WaveSize]` 在翻译之后的波大小核对里判，64 位原子按 `shaderInt64` 的启用位编出，计算导数、四元组表决与扩展的比较采样由翻译库按能力编译。

## 相关的能力字段

| 能力类型 | 字段 | 本驱动回答 | 说明 |
|---|---|---|---|
| 1091 | `ExtendedCommandInfoSupported` | 真 | 报出的最高档不低于 6.8 时为真；放行 `SV_StartVertexLocation` 与 `SV_StartInstanceLocation` |
| 1091 | `SampleCmpGradientAndBiasSupported` | 真 | 还要求 1079 的 `AdvancedTextureOpsSupported` 为真；后者在可转换格式实现后回答真，规则见 [SM 6.7](../sm67/reference.md) |
| 1004 | `AtomicInt64OnDescriptorHeapResource` | 真 | 这是 6.6 的可选能力：报出的最高档不低于 6.6 且表值的 `shaderBufferInt64Atomics` 为真。回答与原因行归[16 位与 64 位运算](../int64-fp16/reference.md)与[着色器模型报告](../sm-caps/reference.md)，探针的 `sm66_int64_heap` 核对描述符表里的缓冲 |

- 1091 的结构是 `D3D12DDI_SHADER_MODEL_6_8_OPTIONS_0110`，两个 `BOOL`，8 字节 [SDK: um/d3d12umddi.h:13673-13679]。运行时只在报出的最高档为 6.8 时查询这一类。
- 1004 的描述符堆一项在 `_0084` 版结构里，回答函数按报出的最高档与适配器表值填，不读设备对象。

## 日志行

能力回答一侧（`d3d12_caps.c`）：

| 触发 | 日志行原文 |
|---|---|
| 1091 的两项回答行 | `pfnGetCaps: Type=1091 DataSize=8 answer=ExtendedCommandInfoSupported=TRUE SampleCmpGradientAndBiasSupported=TRUE`（本驱动的缺省回答；最高档 6.8、1079 的高级纹理操作回答真） |
| 最高档低于 6.8 | `pfnGetCaps: Type=1091 ExtendedCommandInfoSupported=FALSE SampleCmpGradientAndBiasSupported=FALSE: the D3D12 runtime queries this type only at shader model 6.8 and above, the reported shader model is <x.y>` |
| 最高档 6.8 但高级纹理操作假 | `pfnGetCaps: Type=1091 SampleCmpGradientAndBiasSupported=FALSE: the D3D12 runtime requires AdvancedTextureOpsSupported (type 1079) for this field, it is answered FALSE`（单测把 1077 的可转换格式置假时出现，缺省不出现） |
| 1012 的回答行 | `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8 count=10`（判定停在某一条时在末尾写 `capped_by=<条件名>`） |

翻译一侧（`d3d12_shader_dxil.c`、`d3d12_dxil_program.h`）：

| 触发 | 日志行原文 |
|---|---|
| 加一个选项 | `dxil-spirv option <选项名> was not accepted`（选项名如 `COMPUTE_SHADER_DERIVATIVES`、`COMPUTE_SHADER_DERIVATIVES_QUAD`） |
| 程序头的着色器模型越界 | `shader code: shader model <主>.<次> (low16=0x<值>) is outside 6.0 to 6.9, program_version=0x<值>` |

- 上表的回答行与两条原因行都仅写第一次，此后仅计数。
- 型号在原因行里写点号形式（`6.8`），在 1012 的回答行里写下划线形式（`6_8`）。
