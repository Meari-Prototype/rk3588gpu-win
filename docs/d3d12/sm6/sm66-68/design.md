# SM 6.6～6.8 其它的设计

本文件写 6.8 一级的条件、计算着色器导数在 PanVK 与翻译库两侧的处理、隐式 LOD 的取值方式、翻译选项与辅助线程选项。翻译选项原文、SPIR-V 能力与日志行见 [reference.md](reference.md)；单测与探针见 [testing.md](testing.md)。

## 6.8 一级的条件

6.8 一级只有一条条件：Vulkan 1.1 的 `shaderDrawParameters`。它放行 `SV_StartVertexLocation` 与 `SV_StartInstanceLocation`，翻译库把这两个系统值译成 `BaseVertex` 与 `BaseInstance`。PanVK 报告这一项为真，内部设备的启用特性表里也一直有它（第 53 项，`SV_VertexID` 与 `SV_InstanceID` 减基数同样要用）。因此适配器一侧与设备一侧都满足 6.8 这一条；最高档判到 6.9，1012 的列表是 5.1 与 6.0～6.9 十一项（见[着色器模型 6.9](../sm69/design.md)）。

6.8 的可选能力有两项：1091 的 `ExtendedCommandInfoSupported` 与 `SampleCmpGradientAndBiasSupported`。前者放行绘制起点，判定只看报出的最高档，本驱动回答真。后者放行 `SampleCmpGrad` 与 `SampleCmpBias`，除最高档外还要求 1079 的 `AdvancedTextureOpsSupported` 为真；后者在可转换格式实现后回答真（规则见 [SM 6.7](../sm67/design.md)），因此这一位也回答真。运行时不拦这两类着色器，驱动的语料覆盖二维数组、立方体与带偏移的变体。带 `Clamp` 参数的比较采样不在实现范围，原因见下文"带 Clamp 参数的采样"。

同一级的 `[WaveSize(min, max[, preferred])]` 是语法，由波大小核对处理，归[波操作扩展](../wave-ext/design.md)（`D12-SM6-WAVE`）；工作图的层级由 1013 回答 0（本驱动不支持）。扩展的比较采样在翻译一侧的处理见下文"扩展比较采样与绘制起点"。

## 计算着色器导数

PanVK 只在 `PAN_ARCH >= 10` 报告 `VK_KHR_compute_shader_derivatives`，两个特性 `computeDerivativeGroupQuads` 与 `computeDerivativeGroupLinear` 为真。属性 `meshAndTaskShaderDerivatives` 随网格开关报出：架构 10、几何着色器开关打开且 `RK_VK_MESH` 不为 `0` 时为真，与 `meshShader`、`taskShader` 同一判据（网格与任务两个主段都降成计算着色器，求导与计算着色器同一写法）。网格特性可用时，D3D12 的 `DerivativesInMeshAndAmplificationShaders` 因此报真，见[网格与放大着色器](../../advanced/mesh-shaders/reference.md)。

两个导数组的代码生成不同：

- 线性组（`DerivativeGroupLinearKHR`）：NIR 不改代码生成。硬件的 `CLPER` 指令取通道号异或 1 与异或 2 的值，四个连续通道恰好就是一个四元组，与线性的规定相同。
- 四元组组（`DerivativeGroupQuadsKHR`）：`nir_lower_compute_system_values` 在打开 `shuffle_local_ids_for_quad_derivatives` 之后把局部调用号重排成 2x2 块，之后的处理与线性组相同。PanVK 在 `panvk_vX_shader.c` 打开这一项，Vulkan 应用请求四元组导数时因此得到正确的通道配对。

线程组的线程数乘积不是 4 的倍数时，翻译库按没有导数处理：求导改成四元组读，隐式 LOD 改成显式梯度。这一条只在假的后端能力下出现。

## 隐式 LOD

`pan_nir_lower_texture_early` 设置了 `lower_invalid_implicit_lod`，但 `nir_lower_tex` 只在 NIR 不支持隐式 LOD 时才把隐式 LOD 降成 LOD 0。带导数的计算着色器不被降级，纹理指令按 `BI_VA_LOD_MODE_COMPUTED_LOD` 发出，由硬件从同一四元组的其它通道取坐标算 LOD。

这一条没有公开的 ISA 文档，是 [推断]：硬件按四元组自动算 LOD，与着色阶段无关。探针 `sm66_calc_lod` 在开发板上核对：三轮的 `S` 取 4、0.5、256，隐式 LOD 的 `Sample` 应分别取到 2、0、6 级。开发板实测三轮依次取到 2、0、6 级，与期望相同。

## LOD 查询的钳位值

翻译库把 `CalculateLevelOfDetail` 译成 `OpImageQueryLod` 取分量 0，`CalculateLevelOfDetailUnclamped` 取分量 1 [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_sampling.cpp:1864]。Vulkan 规定 `OpImageQueryLod` 返回 `(d_l - level_base, λ')`：`λ'` 是加上偏置、未经钳位的 LOD；`λ` 是 `λ'` 钳到采样器的 `[minLod, maxLod]`；`d' = max(level_base + clamp(λ, 0, q), minLod_imageView)`，`q` 是视图级数 - 1，`minLod_imageView` 是 `VkImageViewMinLodCreateInfoEXT::minLod`（按图像的 mip 号计，没有时为 0）；mipmap 模式为 NEAREST 时 `d_l = nearest(d')`，否则 `d_l = d'` [参考: ext-src/vulkan-docs/chapters/textures.adoc:1683-1761, 3886-3900]。D3D11.3 规定钳位值是实际采样会用的 LOD [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:22819]。D3D12 SRV 的 `ResourceMinLODClamp` 经 `panvk_d3d12_view.c` 交给 `VkImageViewMinLodCreateInfoEXT`，实际采样按它钳，因此钳位值同样要计入它。

`λ'` 是否含采样器的 `MipLODBias`：Vulkan 的定义含偏置；D3D 规范没有写明 `CalculateLevelOfDetail` 与 `CalculateLevelOfDetailUnclamped` 是否含偏置。本机 WARP 上两个查询都含偏置（探针 `sm66_calc_lod` 后三轮，`MipLODBias = 1`，`S = 4` 时为 `3 3 3`）。Mali 的不钳位梯度指令交回的 LOD 是否含采样器描述符里的 LOD 偏置，没有公开文档，本驱动按含偏置处理，是 [推断]，由同一探针在开发板上核对。

编译器后端对 `nir_texop_lod` 发两次梯度指令：第一次开着硬件钳位并取整，第二次不钳位。硬件钳位只按采样器描述符的 min/max LOD 钳，不看纹理的级数（开发板实测：7 级纹理、`MaxLOD = D3D12_FLOAT32_MAX` 的采样器，`λ' = 8` 时硬件钳位值为 8）。因此 PanVK 不用后端的分量 0，在描述符降级 `lower_tex`（`panvk_vX_nir_lower_descriptors.c`）里改写：

1. 纹理与采样器的 deref 换成下标之前，从描述符集读出采样器描述符的第 0、1 字、纹理描述符的级数与纹理描述符的第 3 字。
2. 纹理指令之后，取后端的分量 1 作 `λ'`，钳到 `[采样器 min LOD, min(采样器 max LOD, 级数 - 1)]`。
3. 与视图的最小 LOD 取大：纹理描述符第 3 字 `[0:12]` 的 Minimum LOD（8 位小数的无符号定点）。建视图时 `pan_min_lod_view_space` 已把 `minLod_imageView` 减去视图第一级（不大于第一级时为 0），`pan_min_lod_descriptor` 再夹到 `[0, 级数 - 1]`，存的是视图空间的值，与第 2 步的结果同一坐标，不再换算。
4. 按采样器描述符的 mipmap 模式取整：None 取 0；Nearest 取 `ceil(x + 0.5) - 1`；Trilinear（Vulkan 的 LINEAR）不取整。
5. 分量 1 保持后端的 `λ'`。纹理是空描述符时按 Vulkan 的规定返回 `(0, 0)`。

合起来，分量 0 为 `round(max(clamp(λ', minLod, min(maxLod, q)), minLod_imageView - level_base))`，`round` 按第 4 步的 mipmap 模式。改写之后分量 0 不再被读，编译器后端对 `nir_texop_lod` 只发不钳位的那一次梯度指令；没被读的分量填 0。gallium 读分量 0，仍发两次，结果不变。

算式在 `panvk_nir_lod_query.h`，钳位与取整的次序与上游 mesa 的 `va_lower_lod` 相同 [参考: ext-src/mesa-main/src/panfrost/compiler/pan_nir_lower_tex.c:1152-1222]；上游没有计入视图的最小 LOD，本驱动按 Vulkan 的算式补上。采样器描述符的这两个字与纹理描述符的第 3 字在 Bifrost 与 Valhall 上布局相同（genxml 的 `Sampler` 与 `Texture`），两代共用同一份改写。

gallium 的 panfrost 不经过 PanVK 的描述符降级，后端代码未改，GL `textureQueryLod` 的结果与原先相同。

## 翻译选项

`add_common_options`（`d3d12_shader_dxil.c`）对计算与图形两条路径共用同一组选项：

- 恒加 `DXIL_SPV_OPTION_COMPUTE_SHADER_DERIVATIVES`：`supports_nv` 恒假（PanVK 没有 `VK_NV_compute_shader_derivatives`），`supports_khr` 取设备能力结构里的线性组导数。线性组导数是 6.6 一级的条件，判定到 6.6 之后这一项为真。
- 四元组组能力为真时再加 `DXIL_SPV_OPTION_COMPUTE_SHADER_DERIVATIVES_QUAD`，把 `supports_quad` 置真。能力为假时不加，翻译库退回四元组读与显式梯度。
- 不设 `DXIL_SPV_OPTION_STRICT_HELPER_LANE_WAVE_OPS`：翻译库的缺省值为真，像素着色器的波操作按 D3D12 的规则排除辅助线程。`[WaveOpsIncludeHelperLanes]` 由着色器的属性单独放行，不属于这一选项，见 [SM 6.7](../sm67/design.md)。

内部设备只在架构 10、12、13 上建，这三代都报告两个导数组，因此两个计算导数选项在本驱动上恒加，退回路径只在假后端的单测里出现。

## 打包与解包

`pack_u8`、`pack_s8`、`pack_clamp_u8`、`pack_clamp_s8` 与 `unpack_u8u32`、`unpack_s8s32` 由翻译库译成移位、按位或与饱和。硬件没有对应的打包指令，六个函数的结果与 DXIL 的语义逐位相同，探针 `sm66_pack` 核对边界值。

## 辅助线程判断

`IsHelperLane()` 在计算阶段恒为假：计算着色器没有辅助线程，翻译库把它折叠成常量 0。像素阶段译为 `OpIsHelperInvocationEXT`，要求翻译时打开舍弃到辅助调用的选项；内部设备启用了 `shaderDemoteToHelperInvocation`，这一项一直在启用特性表里。

## 扩展比较采样与绘制起点

- `SampleCmpGrad` 与 `SampleCmpBias` 由翻译库译成显式 LOD 的比较采样：`SampleCmpGrad` 带梯度，`SampleCmpBias` 带偏置。两者要到驱动，1091 的 `SampleCmpGradientAndBiasSupported` 必须为真；这一位现在回答真，运行时不拦这两类着色器。采样器偏置加在显式 LOD 与由梯度计算出的 LOD 上：Vulkan 的 `λ'` 公式与 D3D11.3 的 `biasedLOD` 都把采样器的 `MipLODBias` 计入 [参考: ext-src/vulkan-docs/chapters/textures.adoc:1683-1730]、[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:8318-8323]。WARP 实测三项读数 `1`、`0x3e4ccccd`、`1`；Mali 的梯度与显式 LOD 路径是否加采样器偏置要上板核对（梯度描述带 `lod_bias_disable`）。
- `SV_StartVertexLocation` 与 `SV_StartInstanceLocation` 由翻译库译成 `BaseVertex` 与 `BaseInstance`，声明 `DrawParameters` 能力。内部设备启用了 `shaderDrawParameters`，绘制参数从 DDI 的 `StartVertexLocation` 与 `StartInstanceLocation` 传入。

### 带 Clamp 参数的采样

带 `Clamp` 参数（最小 LOD 钳位）的 `SampleCmpBias`、`SampleCmpGrad` 以及 `Sample`、`SampleGrad` 不属于本驱动的实现：

- PanVK 不报 `shaderResourceMinLod`，翻译库对带这一参数的采样声明 `MinLod` 能力 [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_sampling.cpp:371-400]，能力检查按 `MinLod` 拒绝并写原因。
- dxc 的 `-dumpbin` 显示带 `Clamp` 的着色器带 "Tiled resources" 特性位。按 D3D 的规定这属于平铺资源层级 2，本驱动的 `TiledResourcesTier` 为 0，因此这一项归平铺资源一侧，不在比较采样里补齐。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 6.8 一级按 `shaderDrawParameters` 判 | 起点顶点号与起点实例号只能译成这两个内建，没有别的放行条件；vkd3d-proton 在 6.8 一级同样不检查其它项 | 6.8 一级不设条件，直接按 6.7 放行 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9950-9960] |
| 四元组组在 NIR 里重排局部调用号 | 硬件 `CLPER` 只认线性四元组；重排之后两个导数组共用一套代码生成 | 为四元组组另写一套二进制指令 | PanVK 的 `shuffle_local_ids_for_quad_derivatives` |
| 隐式 LOD 沿用硬件的计算 LOD | 硬件按四元组取坐标算 LOD，改写成显式梯度需要在每个采样处插入求导，代码量与寄存器压力都增加 | 在计算着色器里把每条采样改写成 `OpImageSampleExplicitLod` | [推断]，由探针 `sm66_calc_lod` 核对 |
| LOD 查询的分量 0 在 PanVK 描述符降级里由不钳位的 `λ'` 计算 | 只有描述符降级还能按 deref 读到采样器与纹理描述符；后端发指令时只有下标。后端只在分量 0 不被读时少发一次梯度指令，gallium 一侧的结果不变 | 在后端的第一次梯度指令之后再与级数取小：后端读不到级数与 mipmap 模式，LINEAR 模式仍被无条件取整 | 上游 `va_lower_lod` [参考: ext-src/mesa-main/src/panfrost/compiler/pan_nir_lower_tex.c:1152-1222] |
| 不设严格辅助线程选项 | 翻译库缺省已按 D3D12 的规则排除辅助线程；显式设置与缺省相同，只增加一处可能与库的缺省值脱节的配置 | 显式设成真或假 | 翻译库的 `strict_helper_lane_waveops` 缺省值 |
| 采样器偏置加在显式 LOD 与由梯度计算出的 LOD 上 | Vulkan 的 `λ'` 公式与 D3D11.3 都把 `MipLODBias` 计入这两条路径；WARP 实测与公式一致 | 只加在隐式 LOD 上 | [参考: ext-src/vulkan-docs/chapters/textures.adoc:1683-1730]；[推断]，Mali 一侧上板核对时确认 |
| 带 `Clamp` 参数的采样归平铺资源层级 2 | dxc 给它带平铺资源的特性位，D3D 规定这一档属层级 2；本驱动的 `TiledResourcesTier` 为 0 | 在比较采样里单独实现最小 LOD 钳位 | [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_sampling.cpp:371-400] |
