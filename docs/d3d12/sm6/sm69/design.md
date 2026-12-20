# 着色器模型 6.9 的设计

本文件写 6.9 一级的七条条件与次序、DDI 构建号 0118 的截断、1004 的必需能力自检、DXIL 程序头的上限、两种 dxc、16 位特殊值判断与长向量的翻译结果，以及长向量在 D3D12 一侧的打开。字段、常量与日志行原文见 [reference.md](reference.md)；单测与探针见 [testing.md](testing.md)。

## 6.9 的内容

- 长向量：HLSL 允许 5 到 1024 个分量的向量，用既有的向量模板声明 [参考: ext-src/ms-hlsl-specs-sm69/0026-hlsl-long-vector-type.md:36]；超过 1024 个分量是编译错误 [参考: ext-src/ms-hlsl-specs-sm69/0026-hlsl-long-vector-type.md:240]。
- DXIL 向量：逐元素运算与原始缓冲的向量读接受多于四个分量的向量 [参考: ext-src/ms-hlsl-specs-sm69/0030-dxil-vectors.md]。
- 16 位 `IsSpecialFloat`：`isnan`、`isinf`、`isfinite`、`isnormal` 从 6.9 起对 16 位参数生成 16 位的 DXIL 操作，此前一律隐式转换到 32 位 [参考: ext-src/ms-hlsl-specs-sm69/0038-16bit-isspecialfloat.md:18-34]。
- 必需能力：`Native16BitShaderOpsSupported`、`WaveOps`、`Int64ShaderOps` 从 6.9 起是必需特性 [参考: ext-src/ms-hlsl-specs-sm69/0044-sm69-required-features.md:18-22]。
- 光线追踪相关的两项（不透明微图与着色器执行重排）只在支持光线追踪的设备上必需 [参考: ext-src/ms-hlsl-specs-sm69/0027-shader-execution-reordering.md:1558]。本驱动的 `RaytracingTier` 为 0，这两项不进入判定。

## 判定次序与理由

6.9 一级接在 6.8 一级之后，条件次序固定，条件名按 Vulkan 字段名书写：

| 次序 | 条件 | 理由 |
|---|---|---|
| 1 | `shaderFloat16` | 提案 0044 的原生 16 位 |
| 2 | `shaderInt16` | 同上 |
| 3 | `storageBuffer16BitAccess` | 同上 |
| 4 | `shaderInt64` | 提案 0044 的 64 位整数；波操作已由 6.0 一级保证 |
| 5 | `maintenance9` | 16 位与 64 位位运算的向量形式要 `VK_KHR_maintenance9` 的 `maintenance9` |
| 6 | `longVector` | 长向量；`VK_EXT_shader_long_vector` 的 `longVector` |
| 7 | `maxVectorComponents` 不小于 1024 | 同一扩展的属性；提案给的上限是 1024 [参考: ext-src/ms-hlsl-specs-sm69/0026-hlsl-long-vector-type.md:356] |

- 条次的依据是 vkd3d-proton 的 6.9 一段去掉光线追踪两项 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9966-9985]，加上提案 0044 的三项必需能力。
- 本驱动的表值与启用特性：七条都满足。PanVK 报告 `shaderFloat16`、`shaderInt16`、`storageBuffer16BitAccess`、`shaderInt64`、`VK_KHR_maintenance9` 与 `VK_EXT_shader_long_vector`（`longVector`，`maxVectorComponents = 1024`），内部设备启用 `maintenance9` 与 `longVector`。判定到 6.9，没有不满足的条件。
- 输入结构为 6.9 新增 `shader_int64`、`maintenance9`、`long_vector` 与 `max_vector_components` 四个字段。适配器一侧的表值与设备一侧的能力结构都填这四个字段，由单测核对两处逐字段相等。

## DDI 构建号的截断

6.9 正式版的取值是 `D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118`（`0x00060095`），名字里的 `0118` 是它所要求的 DDI 构建号。编译用的 WDK 10.0.26100.6584 只有 `D3D12DDI_SHADER_MODEL_6_9_EXPERIMENTAL_0108`（`0x00060090`），本仓库因此在本地的规则头里定义 `D3D12_SM_6_9_RELEASE_0118` 并注明出处是 WDK 10.0.28000 的 `d3d12umddi.h`；WDK 10.0.28000 的头里这一项在 `D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118` [SDK: um/d3d12umddi.h:3510]。

- 列表函数在最高档为 6.9 时多写一项本地的正式版取值，形成 5.1 与 6.0～6.9 共十一项。
- 截断写成纯函数 `d3d12_sm_rules_cap_for_ddi(highest, ddi_build, int *capped)`：最高档为 6.9 且 `ddi_build` 小于 118 时返回 6.8 并置 `*capped`，其余原样返回。`ddi_build` 取本驱动报告的最高 DDI 构建号（现为 118）。
- 截断只在适配器一侧做：判定结果先按构建号截断，再让诊断开关 `RK_D3D12_SM_MAX` 向下截，1004 与 1012 都取这一份结果。设备一侧不截断，翻译选项与设备对象上的型号不看 DDI 构建号；两侧不同时现有的"与适配器回答不同"一行仍然写出。
- 截断生效时写一行原因 `pfnGetCaps: shader model capped at 6.8: D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118 needs DDI build 0118, this driver reports DDI build <n>`，1012 的回答行写 `capped_by=DDI build 0118`。
- 现驱动报告 118，判定到 6.9，1012 列出十一项，回答行不带 `capped_by=`。这一行与 `capped_by=DDI build 0118` 在缺省运行里都不出现，由单测把构建号设成 110 时覆盖。
- 两处截断都生效时按后发生的 `RK_D3D12_SM_MAX` 归因。

## 1004 的必需能力自检

1004 的回答函数填完结构后，按实际写入的字段核对提案 0044 的三项：最高档为 6.9 时 `Native16BitOps`、`WaveOps`、`Int64Ops` 必须为真。缺一项时写一行 `pfnGetCaps: Type=1004 answer with shader model 6.9 lacks <字段名>, which shader model 6.9 requires (Native16BitShaderOpsSupported, WaveOps and Int64ShaderOps are required from 6.9)`，不改回答。这是驱动自身的一致性核对，不是运行时的校验串。

本驱动三项都为真：PanVK 报告 `shaderFloat16`、`shaderInt16`、`storageBuffer16BitAccess`、`shaderInt64`，子组操作覆盖计算与片元两个阶段。自检因此不写原因行；它防的是以后某一项被关闭或诊断开关强制置假时回答与 6.9 矛盾。

## DXIL 程序头的上限

程序头接受 `0x0060` 到 `0x0069` 之间的着色器模型（6.0 到 6.9）。高于 6.9 或低于 6.0 的程序头拒绝，原因写实际取值与区间，例如 `is outside 6.0 to 6.9`。`DXIL` 一个字节版本不参与这条拒绝，只核对程序头的低 16 位。

6.9 语料的程序版本是 `0x00050069`，DXIL 字节版本是 `0x109`。

## 两种 dxc

| 用途 | dxc | 版本 | 用于 |
|---|---|---|---|
| 其余全部语料 | Windows SDK 10.0.26100.0 的 `dxc.exe` | `1.8.2502.11` | 5.1 与 6.0～6.8 的各档 |
| 6.9 的三份语料 | Vulkan SDK 1.4.363.0 的 `dxc.exe` | `1.9.0.5512` | `cs_6_9` 三份，另加 `-enable-16bit-types` |

- 生成器按条目指定编译器：`cs_6_9` 一档只用 `--dxc69` 给的编译器，其余条目仍用 `--dxc`。文件头注释写两个版本与"6.9 的条目只能用后者"。
- 换编译器会改变生成文件的字节，因此两种 dxc 只能按条目分开用。缺 `--dxc69` 时跳过 `cs_6_9` 条目并保留头文件里已有的同名条目，不报错，其余条目的字节不变。

## 16 位特殊值判断与四分量原生向量的翻译

- `sm69_isspecial_f16`：`half` 读入，`isnan`、`isinf`、`isfinite`、`isnormal` 四位写出。设备打开原生 16 位选项时，SPIR-V 声明 `Float16`，`OpIsNan` 与 `OpIsInf` 的操作数是 16 位浮点类型，不声明 `LongVectorEXT`。
- `sm69_vec4_native`：`Load<vector<float, 4>>` 读入，乘 2 加 1 后写出。翻译库按四分量原生向量发出 `OpTypeVector` 与 `dx.op.rawBufferVectorLoad.v4f32` 一类的操作，不声明 `LongVectorEXT`；真后端编成 Mali 二进制。
- 这两份与下一节的八分量长向量都在真后端（假 kmod 设备）上编成非空的 Mali 二进制。

## 长向量在 D3D12 一侧的打开

- 翻译库对 1 个与多于 4 个分量的向量直接发出 `OpTypeVector` 并声明 `SPV_EXT_long_vector`，能力编号 5425（`LongVectorEXT`）[参考: ext-src/dxil-spirv/third_party/glslang-spirv/SpvBuilder.cpp:466-474]。
- 内部逻辑设备在物理设备报告 `VK_EXT_shader_long_vector` 时启用这个扩展与 `longVector`。PanVK 在所有架构都报告，因此内部设备启用长向量。启用名单与特性链见[后端设备模式](../../backend/device-mode/design.md)。
- 着色器能力的 `long_vector` 取内部设备启用的 `longVector`；`max_vector_components` 在 `long_vector` 为真时取物理设备的 `maxVectorComponents`（1024），否则为 4。适配器一侧按架构号的表值（`d3d12_sm_inputs_for_arch`）在架构 10、12、13 上都是真与 1024。
- 编译入口 `panvk_d3d12_spirv_caps_supported` 按内部设备启用的特性核对码流声明的能力。内部设备启用了 `longVector`，5425 放行，长向量码流经 SPIR-V 前端与 Mali 编译器编成二进制。前端怎样降低长向量见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/design.md)。
- `sm69_long_vector8` 在真后端（假 kmod 设备）上编成 768 字节的 Mali 二进制，工作组 16×1×1。

物理设备不报告 `VK_EXT_shader_long_vector` 时，内部设备不启用这个扩展与 `longVector`，建设备时写一行原因，设备仍然建成：

- 着色器能力为假与 4，判定停在 6.8，第一个不满足的条件名是 `longVector`。
- 编译入口对声明 5425 的码流返回 `VK_ERROR_FEATURE_NOT_PRESENT`，不交出对象。
- 拒绝行写出阶段、SPIR-V 大小、能力名与编号、内部逻辑设备没有启用这一能力，并补一句 `needs longVector (VK_EXT_shader_long_vector), not supported by the GPU's Vulkan driver`。原文见 [reference.md](reference.md)。
- 同一能力只写一次原因，此后仅计数。

## 限制

- 运行时一侧：开发板现装的 ARM64 `D3D12Core.dll` 不识别 `0x00060095`，把 1012 的最高档截到 6.8。驱动一侧判到 6.9，应用在现装运行时上仍得到 6.8；上板验证 6.9 的行为要经 Agility SDK 的应用本地加载。见[运行时对能力的查询](../../loading/caps/platform.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 6.9 的七条按固定次序写在判定函数里 | 判定是纯函数，某一项补齐之后由同一份代码往上判；条件名用于日志 | 只在适配器一侧判 6.9 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9966-9985] |
| 6.9 正式版常量写在本地规则头 | 编译用的 WDK 没有这一项；列表与判定要写出正式版取值 | 只写实验版 `0x00060090` | [SDK: um/d3d12umddi.h:3510] |
| 按 DDI 构建号截断只在适配器一侧做 | 翻译与设备型号不依赖 DDI 构建号；设备建成后仍按 GPU 能力判 | 设备一侧也截断，或在构建号不足时让建设备失败 | [推断] |
| 1004 自检只写原因、不改回答 | 诊断开关强制置假时要能用运行时自己的核对复现矛盾 | 自检失败时改写回答 | [参考: ext-src/ms-hlsl-specs-sm69/0044-sm69-required-features.md:18-22] |
| 6.9 语料只用 Vulkan SDK 的 dxc | Windows SDK 的 dxc 不识别 `cs_6_9`；换编译器会改变已有条目的字节 | 用同一份 dxc 生成全部语料 | 语料生成器的文件头注释 |
| 内部设备只在物理设备报告 `VK_EXT_shader_long_vector` 时启用长向量 | 启用物理设备没有报告的特性会使建设备失败；不报告时停在 6.8、拒绝长向量码流，设备仍可用 | 无条件启用；不报告时让建设备失败 | 本模块的选择 |
| 长向量的拒绝行写能力编号、名字与 `needs longVector` | 能力名表没有某项时只写名字会是 `unknown`；写出编号与 `needs longVector` 能看出缺的是哪一项 | 只写 `unknown capability`，或静默拒绝 | 本模块的选择 |
