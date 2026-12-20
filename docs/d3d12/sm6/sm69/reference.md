# 着色器模型 6.9 的参考

上级：[着色器模型 6.9](README.md)。判定规则见 [design.md](design.md)；单测与探针见 [testing.md](testing.md)。

## 6.9 一级的条件

| 条件名 | 输入字段 | 来源 | 本驱动的取值 |
|---|---|---|---|
| `shaderFloat16` | `shader_float16` | `shaderFloat16` | 真 |
| `shaderInt16` | `shader_int16` | `shaderInt16` | 真 |
| `storageBuffer16BitAccess` | `storage_buffer_16bit` | `storageBuffer16BitAccess` | 真 |
| `shaderInt64` | `shader_int64` | `shaderInt64` | 真 |
| `maintenance9` | `maintenance9` | `VK_KHR_maintenance9` 的 `maintenance9` | 真（内部设备启用） |
| `longVector` | `long_vector` | `VK_EXT_shader_long_vector` 的 `longVector` | 真（内部设备启用） |
| `maxVectorComponents` | `max_vector_components` | 同一扩展的属性 | 1024 |

七条都满足，判定到 6.9。`max_vector_components` 的门槛是 1024。物理设备不报告 `VK_EXT_shader_long_vector` 时，后两项为假与 4，判定停在 6.8，第一个不满足的条件是 `longVector`。

## 6.9 正式版与列表

| 项 | 取值 | 说明 |
|---|---|---|
| 6.9 正式版 | `D3D12_SM_6_9_RELEASE_0118`（`0x00060095`） | 本地规则头的常量，出处是 WDK 10.0.28000 的 `D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118` [SDK: um/d3d12umddi.h:3510] |
| 6.9 实验版 | `D3D12DDI_SHADER_MODEL_6_9_EXPERIMENTAL_0108`（`0x00060090`） | 编译用的 WDK 10.0.26100.6584 里只有这一项；本驱动不报 |
| 6.8 正式版 | `D3D12DDI_SHADER_MODEL_6_8_RELEASE_0108`（`0x00060085`） | 截断后的最高档 |
| 要求的 DDI 构建号 | 118 | 正式版名字里的 `0118`；本驱动报告 118 |

1012 的列表在最高档为 6.9 时是十一项：

| 次序 | 取值 | 型号 |
|---|---|---|
| 1～10 | `_5_1_RELEASE_0011` 与 `_6_0_RELEASE_0011` 到 `_6_8_RELEASE_0108` | 5.1 与 6.0～6.8 |
| 11 | `D3D12_SM_6_9_RELEASE_0118` | 6.9 |

## 1012 与 1004 的日志行

| 触发 | 日志行原文 |
|---|---|
| 1012，缺省（判到 6.9） | `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8,6_9 count=11` |
| 1012，判定停在 6.8 的 `longVector` | `… 6_7,6_8 count=10 capped_by=longVector` |
| 1012，DDI 构建号不到 118 | `… count=10 capped_by=DDI build 0118` |
| 1012，诊断开关截断 | `… capped_by=RK_D3D12_SM_MAX` |
| DDI 构建号截断 | `pfnGetCaps: shader model capped at 6.8: D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118 needs DDI build 0118, this driver reports DDI build <n>` |
| 1004 缺 6.9 的必需能力 | `pfnGetCaps: Type=1004 answer with shader model 6.9 lacks <字段名>, which shader model 6.9 requires (Native16BitShaderOpsSupported, WaveOps and Int64ShaderOps are required from 6.9)` |

- DDI 截断行只写第一次；两处截断都生效时 `capped_by=` 写 `RK_D3D12_SM_MAX`。
- 1004 的三项自检只看本版结构写出的字段，缺一项写一行，不改回答。字段名是 `Native16BitOps`、`WaveOps` 或 `Int64Ops`。
- 1012 的型号名在下划线的形式里写（`6_9`），原因行里的型号写点号形式（`6.9`）。
- `RK_D3D12_SM_MAX` 的可选值在加入 6.9 之后是 `6_0` 到 `6_9`；无法识别时按缺省不截断并写一行原因。

## DXIL 程序头

| 项 | 取值 |
|---|---|
| 接受的低 16 位范围 | `0x0060` 到 `0x0069` |
| 上限常量 | `D3D12_DXIL_SHADER_MODEL_6_9`（`0x0069`） |
| 6.9 语料的程序版本 | `0x00050069` |
| 6.9 语料的 DXIL 版本 | `0x109` |

| 情形 | 原因串（节选） |
|---|---|
| 高于 6.9 或低于 6.0 | `shader code: shader model <x.y> (low16=0x<值>) is outside 6.0 to 6.9` |
| 6.10 的程序头 | 与上面同一句，`low16=0x006a`，原因里有 `6.9`，拒绝 |

`DXIL` 一个字节版本的取值不参与拒绝，只核对程序头的低 16 位。

## 6.9 语料

工作组都是 16×1×1，条目都用 `-enable-16bit-types`：

| 条目 | 档位 | 内容 | 期望的翻译结果 |
|---|---|---|---|
| `sm69_isspecial_f16` | `cs_6_9` | `half` 读入，`isnan`、`isinf`、`isfinite`、`isnormal` 四位写出 | `OpCapability Float16`；`OpIsNan`、`OpIsInf` 的操作数是 16 位浮点；没有 5425 |
| `sm69_vec4_native` | `cs_6_9` | `Load<vector<float, 4>>` 读入，乘 2 加 1 后写出 | 四分量原生向量；没有 5425 |
| `sm69_long_vector8` | `cs_6_9` | 八分量浮点向量，逐元素乘 2 加 1 | 声明 `OpCapability` 5425 与 `OpExtension "SPV_EXT_long_vector"`；真后端上编成 768 字节的 Mali 二进制 |

- 三份都由 Vulkan SDK 1.4.363.0 的 dxc `1.9.0.5512` 生成，生成器参数是 `--dxc69`。
- 其余语料由 Windows SDK 10.0.26100.0 的 dxc `1.8.2502.11` 生成，两种编译器按条目分开用。
- 在真后端上三份都编成非空的 Mali 二进制，工作组 16×1×1。内部设备不启用长向量时，第三份在能力核对处拒绝，返回值 `VK_ERROR_FEATURE_NOT_PRESENT`，不交出对象。

## 长向量的拒绝

内部设备启用了 `longVector`（PanVK 报告长向量）时，长向量码流放行，不写这一行。下表与原因行只在内部设备没有启用 `longVector` 时出现，即物理设备不报告 `VK_EXT_shader_long_vector`。

| 项 | 内容 |
|---|---|
| 能力编号 | 5425 |
| 能力名 | `LongVectorEXT` |
| SPIR-V 扩展 | `SPV_EXT_long_vector` |
| 触发 | 向量分量数为 1 或多于 4，翻译库直接发出 `OpTypeVector` [参考: ext-src/dxil-spirv/third_party/glslang-spirv/SpvBuilder.cpp:466-474]；内部设备没有启用 `longVector` |
| 拒绝点 | `panvk_d3d12_spirv_caps_supported` 返回 `VK_ERROR_FEATURE_NOT_PRESENT` |
| 返回值 | 与其它未启用能力相同：`VK_ERROR_FEATURE_NOT_PRESENT`，不交出对象 |

原因行的原文：

```
panvk_d3d12: shader compile rejected: stage 0x<阶段>, spirv_size <字节数>: the module declares OpCapability LongVectorEXT (5425), which the internal logical device does not enable (<the physical device reports it|the physical device does not report it either>); needs longVector (VK_EXT_shader_long_vector), not supported by the GPU's Vulkan driver
```

- 同一能力只写第一次，此后由计数汇总。
- 能力名取自 SPIR-V 文法的能力名表。名表没有某项时按编号写 `capability <编号>`；5425 在名表里，按上面的写法写。

## 设备一侧的着色器能力

`struct d3d12_shader_caps` 为 6.9 新增三个字段，PanVK 一侧的取值如下：

| 字段 | 取值 |
|---|---|
| `maintenance9` | 内部逻辑设备启用的 `maintenance9` |
| `long_vector` | 内部逻辑设备启用的 `longVector`（随 `VK_EXT_shader_long_vector` 启用） |
| `max_vector_components` | `long_vector` 为真时取物理设备的 `maxVectorComponents`（PanVK 报告 1024）；否则为 4，因为不打开长向量时 SPIR-V 的向量最多四个分量 |

这三项换成 `struct d3d12_sm_inputs` 的同名字段之后参与判定；单测核对换算结果与按架构 10 的表值逐字段相等。

## 电脑上的检查

单测 `D12-SM6-CAPS (rules)`（`src/panfrost/d3d12/tests/d3d12_sm_rules_test.c`）核 6.9 的条件、列表与截断，`D12-LOAD-CAPS`（`tests/d3d12_caps_test.c`）核 1012 与 1004 的日志行，`D12-DXIL-CONT`（`tests/d3d12_dxil_program_test.c`）核程序头，`D12-DXIL-NIR`（`tests/d3d12_shader_dxil_test.c`）核翻译结果，`D12-DXIL-HOOK`（`tests/d3d12_shader_compile_test.c`）核真后端。覆盖范围见 [testing.md](testing.md)。
