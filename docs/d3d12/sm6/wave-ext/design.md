# 波操作扩展的设计

本文件写各阶段的波操作、波操作的展开、子组大小的固定值与计算着色器的波大小核对。字段与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 子组大小固定为 16

翻译入口传给翻译库的子组属性选项 `DXIL_SPV_OPTION_SUBGROUP_PROPERTIES` 有两个数：子组大小的下限与上限，两个都取 `D3D12_SHADER_DXIL_SUBGROUP_SIZE`（16）。理由：PanVK 在架构 9 及以上把 `minSubgroupSize` 与 `maxSubgroupSize` 都报告为 16（`pan_compiler.h` 的 `pan_subgroup_size`），1004 的波宽也按 16 回答。上下限相同表示子组大小固定，波操作与四元组操作按 16 生成。

## 各阶段的波操作

D3D 规定除四元组以外的波操作在所有着色器阶段可用 [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:16]。`WaveOps` 不按阶段回答：判定在 6.0 一级仅要求子组阶段含片元与计算，与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9798-9800]；其余阶段里的波操作照样翻译。

子组阶段的表值按架构取，与 PanVK 物理设备的报告逐字段相等：

| 架构 | 表值 | 阶段 |
|---|---|---|
| 10 | `0x3f` | 顶点、外壳、域、几何、片元、计算（几何开关的缺省为打开） |
| 12、13 | `0x30` | 片元、计算 |

- 当几何链可用时，顶点与域着色器里结果取决于通道组成的波操作改在计算上执行，几何着色器的波操作结果由主 GS 转交给 rast 段，做法见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/design.md)（`UMC-CC-SM6`）。
- 当几何链不可用时（架构 12、13，或 `RK_VK_GS=0`），顶点与域着色器仍按硬件顶点阶段编译，PanVK 写一行降级原因，建管线不失败。原因：`WaveOps` 不能按阶段部分回答。限制：这时顶点与域着色器里这类波操作的结果没有保证。
- 本模块不改翻译与内部设备，阶段位由 `panvk_d3d12_internal_shader_caps` 从物理设备属性取。

## WaveMatch 与多前缀

`WaveMatch` 与 `WaveMultiPrefixSum` 是 SM 6.5 的波操作。vkd3d-proton 对这一档的结论是：6.5 必需的只有 WaveMulti 与 WaveMultiPrefix 两类波操作，它们直接映射到普通的波操作 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9879-9886]。因此 6.5 一级没有硬性要求。

- `WaveMatch` 返回与当前线程值相同的线程掩码，每个线程四个双字（128 位）。翻译库用普通子组操作生成这一掩码，能力前提是 6.0 一级要求的子组操作与阶段。
- `WaveMultiPrefixSum` 在 `WaveMatch` 分出的组内做前缀和，同样由普通子组操作展开。
- 不设 `DXIL_SPV_OPTION_SUBGROUP_PARTITIONED_NV`：这一选项让翻译库使用 `VK_NV_shader_subgroup_partitioned` 的分区操作，PanVK 没有这个扩展。

## 四元组操作

6.0 一级要求子组操作含 quad 位，D3D12 的四元组操作（`QuadReadLaneAt` 一类）按它译出。PanVK 在子组操作里报告 quad 位，判定在 6.0 一级满足这一条。

SM 6.7 的 `QuadAny` 与 `QuadAll` 要求 `shaderQuadControl`。PanVK 报告这一项为真，内部逻辑设备随 `VK_KHR_shader_quad_control` 启用它（第 91 项），设备上的能力结构里这一项为真。判定停在 6.8 的 `longVector`，这一项已满足，不影响报告的档位。

## 计算着色器的波大小核对

计算路径在翻译库编译之后、取 SPIR-V 之前核对波大小要求。查询是 `dxil_spv_converter_get_compute_wave_size_range` 与 `dxil_spv_converter_get_compute_required_wave_size`，两者都在编译之后调用。

| 查询结果 | 处理 |
|---|---|
| 区间查询失败 | 拒绝，原因写"翻译库没有返回波大小区间" |
| 没有要求（下限为 0） | 放行 |
| 要求恰好是 16 | 放行 |
| 要求是一个区间，16 在区间内 | 放行 |
| 其余（要求别的宽度，或区间不含 16） | 拒绝，原因写要求的取值与 GPU 的固定值；管线状态返回 `E_INVALIDARG` |

- 固定值取 16：GPU 的子组宽固定为 16。程序按别的波宽写时，编出的 SPIR-V 在固定波宽的 GPU 上结果不对。
- 区间查询仅返回下限、上限为 0 时，按固定值处理（上限等于下限）。
- 有必需值时原因按必需值写；区间不固定时必需值一项查询失败，原因按区间写。
- 拒绝时释放翻译结果。原因行同一原因仅写第一次：应用会重试同一份程序，重复行会让日志被占满。
- 图形阶段不核对：`[WaveSize]` 仅作用于计算着色器。
- 不向 PanVK 传 `requiredSubgroupSize`：波宽固定为 16，放行的程序都按 16 编出。

## SM 6.6 的 [WaveSize]

`[WaveSize]` 是 SM 6.6 的语法 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_WaveSize.md]。本驱动的 1012 在架构 10、12、13 上最高一档是 6.8（`d3d12_sm_rules.h` 的判定，第一个不满足的条件是长向量 `longVector`），运行时放行 6.6 的 DXIL 程序，带 `[WaveSize]` 的计算着色器到达驱动的翻译入口，由"计算着色器的波大小核对"一节的规则决定译出或拒绝。

DXIL 程序头放行 6.0～6.9。单测把 `cs_6_6` 的语料直接交给翻译入口，要求 16 的译出，要求 32 的被拒。探针里 `sm6_wavesize16` 一项在设备报出的最高档低于 6.6 时输出 `SKIP reason=shader_model`；电脑上的 WARP 报告的波宽区间是 4..4，这一项输出 `SKIP reason=wave_size`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 子组属性选项的上下限都取 16 | 与 PanVK 报告的子组大小、1004 的波宽一致 | 仅设下限、上限留空，或按可变子组大小生成 | `pan_subgroup_size`（`pan_compiler.h`） |
| 不设 `SUBGROUP_PARTITIONED_NV` | PanVK 没有 `VK_NV_shader_subgroup_partitioned`，WaveMatch 与多前缀用普通子组操作展开 | 设这一选项，使用分区操作 | `panvk_vX_physical_device.c` 的扩展表 |
| 波大小仅接受 16 或含 16 的区间 | GPU 的子组宽固定为 16，别的宽度在固定波宽上结果不对 | 把要求的宽度传给 PanVK 的 `requiredSubgroupSize`（固定波宽下无法满足） | [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_WaveSize.md] |
| 拒绝的原因同一原因仅写第一次 | 应用会重试同一份程序，重复行会让日志被占满 | 每次翻译都写 | [推断] |
| `WaveOps` 不按阶段回答，子组阶段的表值按架构随 PanVK 的报告 | 6.0 一级仅要求片元与计算；表值须与 PanVK 的报告逐字段相等，由单测核对 | 按顶点阶段是否可用回答 `WaveOps`：这一位不分阶段，回答假会让只在像素与计算里用波操作的应用失去 6.0 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9798-9800] |
| 图形阶段不核对波大小 | `[WaveSize]` 仅作用于计算着色器 | 两条路径都核对 | [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_WaveSize.md] |
