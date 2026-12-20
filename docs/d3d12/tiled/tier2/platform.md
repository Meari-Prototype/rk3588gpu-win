# 层级 2 语义的平台规则

本文件写层级 2 只属于规范、翻译库、PanVK、参考实现与运行时的外部规则：规范对层级 2 的要求、带状态返回的读与逐采样钳制的定义、翻译库对带反馈读的限制、PanVK 的稀疏特性、vkd3d-proton 的判法，以及运行时在 11_0 设备上对层级 2 的处理（开发板实测）。本驱动的做法见 [design.md](design.md)。

原文取自本机的规范、源码与议题记录：

- D3D11 功能规范第 5.9 节（D3D12 的保留资源沿用其层级定义）：`ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm`，引用写作 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:<行号>]`。
- 翻译库 dxil-spirv：`ext-src\dxil-spirv`。
- 参考实现 vkd3d-proton：`ext-src\vkd3d-proton`。
- PanVK 的上游议题记录：`ext-src\freedesktop-panfrost-sparse-issues\`。

## 规范对层级 2 的要求

规范第 5.9.7.2 节逐条列出层级 2 的要求：

- 功能等级："Hardware at Feature Level 11.1 minimum." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6825]
- 着色器指令："Shader instructions for clamping LOD and mapped status feedback are available." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6827]
- NULL 块的读："Reads from non-mapped tiles return 0 in all non-missing components of the format, and the default for missing components." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6828-6829]
- NULL 块的写："Writes to non-mapped tiles are stopped from going to memory but may end up in caches that subsequent reads to the same address may or may not pick up." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6830]
- 跨 NULL 块的过滤："Texture filtering with a footprint that straddles NULL and non-NULL tiles contributes 0 (with defaults for missing format components) for texels on NULL tiles into the overall filter operation." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6831]
- 反馈："NULL texel accesses cause the CheckAccessFullyMapped operation on the status feedback for a texture read to return false. This is regardless of how the texture access result may get write masked in the shader and how many components are in the texture format" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6834-6835]
- 归约过滤："Min/Max reduction filtering is supported." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6840]
- 打包与数组限制：有一边小于标准块尺寸的级打包；"Tiled resources with any mipmaps less than standard tile size in any dimension are not allowed to have an array size larger than 1." [参考: ext-src/ms-win32-d3d11-tiled/tier-2.md:22]

层级 1 明确不提供 LOD 钳制与状态反馈，也不支持归约过滤 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6801、6817]。

## 带状态返回的读与逐采样钳制

- `CheckAccessFullyMapped` 对本次访问的状态回答"所有被访问的数据都已映射"为真 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6061-6063]。
- 权重为 0 的纹素不计："These 0 weight texels do not contribute to the filter result at all, so if they happen to fall on NULL tiles they don't count as an unmapped access." 跨多个 mip 的过滤同样适用 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6064-6068]。
- 分量少于 4 的格式：落在 NULL 块上的纹素一律报告为未映射，与着色器看哪些分量无关 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6070-6072]。
- 足迹可以保守估计："The application can make conservative guesses based on knowing the coordinates it used for access, as well as using the lod instruction which returns what the hardware lod calculation is." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6082-6084]
- 逐采样钳制："The hardware performs max(fShaderMinLODClamp,fComputedLOD) in the same place in the LOD calculation where the per-Resource MinLOD clamp occurs (which is also a max())." 钳制值在视图的 mip 编号空间里 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6096-6099]。
- `lod` 指令返回钳制后与未钳制两个 LOD；钳制后的值计入资源的钳制，不计逐采样钳制 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6103-6105]。
- 采样器的 LOD 计算：由着色器给出或由导数计算出的 LOD 先加 `MipLODBias`（`sample_b` 另加偏置），再按 `MinLOD`、`MaxLOD` 钳制，`MinLOD > MaxLOD` 时 `MinLOD` 优先 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:8318-8325]。

## 翻译库

翻译库把 DXIL 带 `status` 输出的读译成 SPIR-V 的 `OpImageSparse*` 与 `OpImageSparseTexelsResident`，把钳制译成 `MinLod` 操作数，码流因此声明 `SparseResidency`（41）与 `MinLod`（42）两项能力。

原始与结构化缓冲在本驱动的描述符堆里映射成 SSBO，根描述符映射成缓冲设备地址。翻译库对这两种取址方式的带反馈读都中止翻译：

- 缓冲设备地址："Cannot use BDA and sparse feedback." [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_buffer.cpp:1034]
- SSBO："Cannot use SSBOs and sparse feedback." [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_buffer.cpp:1106]

层级 2 要求所有资源类型的带状态读都可用，这一条因此使层级 2 不满足。

`spirv_to_nir` 对物理设备没有报告的能力只写一行 `Unsupported SPIR-V capability: <名> (<号>)` 警告，仍然翻译 [参考: ext-src/mesa-main/src/compiler/spirv/spirv_to_nir.c:5067]。放行与否由编译接入在此之前的能力核对决定。

## PanVK 的稀疏特性

`panvk_vX_physical_device.c` 在 v10 上的报告：

| 项 | 取值 | 对本模块的影响 |
|---|---|---|
| `shaderResourceResidency` | 假 | 纹理单元不给驻留状态，带状态返回的读由着色器降级模拟 |
| `shaderResourceMinLod` | 假 | 纹理单元不收逐采样的最小 LOD，钳制由着色器降级改写 |
| `sparseResidencyNonResidentStrict` | 假 | NULL 块读不保证为 0，NULL 块改绑每份资源自己的零页 |
| `sparseResidencyAlignedMipSize` | 真 | 宽高不是块形状整数倍的级放进 mip 尾，mip 尾起点不晚于层级 1 的打包起点；层级 2 的打包起点更晚时对不上 |
| `filterMinmaxSingleComponentFormats` | 架构 10 起为真 | 归约过滤可用 |
| `sparseResidencyAliased` | 假 | 不作层级的条件（见下） |

`sparseResidencyAliased` 为假的原因见上游议题："We should be able to trivially support sparseResidencyImageAliased but when it's turned on CTS ends up failing." [参考: ext-src/freedesktop-panfrost-sparse-issues/issue-237.json:1]

PanVK 一侧的能力核对放行两项能力的条件、降级回调的登记见 [design.md](design.md) 的"调用位置与登记"。

## vkd3d-proton 的判法

vkd3d-proton 的 `d3d12_device_determine_tiled_resources_tier` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:8985-9008]：

- 层级 1：`sparseBinding`、`sparseResidencyAliased`、`sparseResidencyBuffer`、`sparseResidencyImage2D`、`residencyStandard2DBlockShape`，以及有稀疏绑定队列。
- 层级 2：另要 `shaderResourceResidency`、`shaderResourceMinLod`、`residencyAlignedMipSize` 为假、`residencyNonResidentStrict` 与 `filterMinmaxSingleComponentFormats`。

本驱动与它不同之处：

| vkd3d-proton 的条件 | 本驱动 | 理由 |
|---|---|---|
| `sparseResidencyAliased` | 不作条件 | PanVK 报假的原因是一致性测试失败、失败的用例未知；D3D12 的重复映射以开发板上的块映射与重复映射用例为准 |
| 稀疏绑定队列 | 不作条件 | 页表更新经后端表排在 D3D12 队列的同步点之后，不经 Vulkan 的稀疏绑定队列 |
| `shaderResourceResidency`、`shaderResourceMinLod` | 改为"着色器降级已编进" | 着色器降级模拟这两项 |
| `residencyNonResidentStrict` | 改为"驻留表与零页清零已编进" | 零页与清零给出 NULL 块读 0 |
| `residencyAlignedMipSize` 为假 | 改为 mip 尾规则表逐项核对 | PanVK 报真，但只要规则表里每张纹理的 mip 尾起点不早于层级 2 的打包起点，块号空间就与运行时一致 |
| — | 另加"原始与结构化缓冲的带状态读可以翻译" | 本驱动把这两种缓冲映射成 SSBO 与缓冲设备地址，翻译库对两者都没有稀疏反馈（上一节"翻译库"） |
| — | 另加"功能等级不低于 11_1" | 规范的层级 2 要求，运行时在 11_0 设备上改写回答（下一节） |

## 运行时在 11_0 设备上把层级 2 改为 1

以下是开发板实测，`RK_D3D12_LEVEL=11_0`、`RK_D3D12_TILED_TIER=2`，探针 `d3d12probe -tile -tier2`，两个架构逐项相同。当时驱动按开关回答层级，尚未按判定回答。

- 驱动读到开关并回答 `TiledResourcesTier=2`（日志中 26 处）。
- 探针经 `CheckFeatureSupport(D3D12_OPTIONS)` 读回 `tier=1`。

结论：运行时在 11_0 设备上把驱动回答的层级 2 改为 1。这与规范的"Hardware at Feature Level 11.1 minimum"一致；运行时据此改写是推断 [推断]。因此，判定把"报出的功能等级不低于 11_1"列为层级 2 的一条，功能等级低于 11_1 时回答 1，不让运行时改写。

同一次运行里，层级 2 的五项子测试都输出 `SKIP reason=tier`（读回的层级是 1）。

## 未取得的事实

- 运行时在 11_1 设备上是否接受层级 2：未取得。当前判定在 11_1 上仍为层级 1（缓冲的带状态读与 mip 尾两条），驱动不回答层级 2。
- 建 `D3D12_FILTER_MINIMUM_*` 与 `D3D12_FILTER_MAXIMUM_*` 采样器的返回码：未取得。
- 带反馈与带 `_cl` 的计算管线状态建立的返回码：未取得。
- `nir_texop_lod` 的两个分量、数组切片的取整、`gather` 的级与双线性权重为 0 的纹素在 Mali 上的行为：未取得，见 [design.md](design.md) 的"保守性"中的四项推断。
