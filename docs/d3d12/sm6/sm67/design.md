# SM 6.7 的设计

本文件写四元组表决与含辅助线程的波操作怎样翻译、四元组控制与最大重汇合在内部设备与翻译选项上的落点、1079 两项的回答规则、PanVK 的多重采样存储图像，以及多重采样纹理的 UAV。字段、SPIR-V 与日志行见 [reference.md](reference.md)；单测与探针见 [testing.md](testing.md)。

## 四元组表决

`QuadAny` 与 `QuadAll` 是 6.7 的语法，判定要求 `shaderQuadControl` 与 `shaderMaximalReconvergence` 都为真。翻译库按设备能力选择两条路径：

- 两项能力为真时，翻译库在选项 `QUAD_CONTROL_RECONVERGENCE` 下发出 `SPV_KHR_quad_control` 的原生表决 `OpGroupNonUniformQuadAnyKHR` 与 `OpGroupNonUniformQuadAllKHR`。
- 能力为假或不加这个选项时，`QuadAny` 退回用四元组广播拼出的辅助函数（`OpFunctionCall`），结果与原生表决相同，指令数更多。

内部设备启用两项能力（见下文"内部设备与翻译选项"），因此本驱动上走原生表决。

## 含辅助线程的波操作

`[WaveOpsIncludeHelperLanes]`（`ps_6_7` 起）声明波操作要包含辅助线程。D3D12 的缺省是不包含：翻译库把像素着色器里参与波操作的辅助线程屏蔽掉，`WaveActiveCountBits` 一类的结果因此按活跃线程计。带这个属性时，翻译库设置 SPIR-V 的执行方式，让辅助线程参与波操作；四元组表决还要整四元组在场，因此同时发出 `RequireFullQuadsKHR` 与 `QuadDerivativesKHR`，并在两项能力为真时带 `MaximallyReconvergesKHR`。

探针 `sm67_helper_ps` 用同一个像素着色器编两条管线，一条带属性、一条不带：带属性的像素 (0,0) 为 `(4, 3, 1, 0)`，不带为 `(1, 0, 1, 0)`。这一对取值同时核对辅助线程是否参与与四元组是否完整。

## 内部设备与翻译选项

PanVK 把 `shaderQuadControl` 与 `shaderMaximalReconvergence` 报告为真。内部设备按扩展报告启用两个特性：`VK_KHR_shader_maximal_reconvergence` 随 Vulkan 1.1 报告，`VK_KHR_shader_quad_control` 随 Vulkan 1.2 报告，后者依赖前者，扩展本身没有报告或特性没有启用时两个特性一并收成假。两个特性与 6.7 一级的判定读同一份启用值。

`add_common_options` 在两项能力都启用时加 `DXIL_SPV_OPTION_QUAD_CONTROL_RECONVERGENCE`：`supports_quad_control` 与 `supports_maximal_reconvergence` 置真，`force_maximal_reconvergence` 置假。置假的原因是最大重汇合只应在着色器请求时生效：强制打开会改变没有请求这条语义的着色器的收敛行为。

## 1079 的两项

1079 的结构是 `D3D12DDI_OPTIONS_DATA_0093`，两个 `BOOL`，8 字节 [SDK: um/d3d12umddi.h:11254-11263]。两项由同一个取值函数按报出的最高档与适配器表值计算，1004 的自检与 1079 的回答共用这份取值。

- `AdvancedTextureOpsSupported`：前提有三条，最高档不低于 6.7、`maintenance8` 已启用、1077 的 `RelaxedFormatCastingSupported` 为真。规范把可转换格式当作这一位的前提（`HLSL_SM_6_7_Advanced_Texture_Ops.md` 的 "Capability Queries" 一节），可变偏移的纹理访问由 `maintenance8` 放行。现状：最高档 6.8、`maintenance8` 与 1077 的可转换格式三条都满足，这一位回答真。可转换格式的列表已并入，同一个函数回答真，这一位随之回答真，不另改这一处判断。
- `WriteableMSAATexturesSupported`：最高档不低于 6.7、`shaderStorageImageMultisample` 已启用、存储图像的采样数掩码覆盖彩色图像的采样数掩码、`AdvancedTextureOpsSupported` 为真，四条都满足时为真。第三条的原因是 D3D12 只有一位，而 Vulkan 的两组采样数可以不同：应用能建出的多重采样纹理都可能需要 UAV。第四条的原因是 dxc 给写 `RWTexture2DMS` 的 `TextureStoreSample` 同时置高级纹理操作与可写多重采样纹理两个着色器特性位，运行时建管线状态之前按设备能力核对这两位，高级纹理操作为假时以 `E_INVALIDARG` 拒绝，调用到不了驱动；依据与校验串见[着色器模型报告](../sm-caps/design.md)的"1079 的两项与着色器特性位"。现状：四条都满足，回答真；可转换格式的列表已并入、高级纹理操作回答真，这一位随之回答真，不另改这一处判断。PanVK 的多重采样存储图像与下文多重采样纹理的 UAV 因此都可用。

运行时在最高档低于 6.7 而任一位为真时以 `0x887A0020` 终止建设备。为假的一项写一次原因，按不满足的那一条写。

## PanVK 的多重采样存储图像

PanVK 只在 `PAN_ARCH >= 10` 报告 `shaderStorageImageMultisample` 与存储图像的采样数。存储图像的采样数取彩色图像那一组（`panvk_get_sample_counts`），两组相同；Bifrost 的存储图像仍是单采样，因此架构 9 以下不报告。

格式查询对带存储用途的二维、最优图像照样回答多重采样计数：查询带 `STORAGE_IMAGE_BIT` 时按存储图像的特性回答，格式没有存储图像特性时不报采样数。建资源与格式能力查询读同一份结果。

存储图像视图的描述符本来就带采样数：`pan_storage_texture_emit` 的 `cfg.sample_count` 取视图的采样数，Valhall 用二维维度加采样数，没有单独的多重采样维度。本次只补注释，不改描述符的填法。依据：Valhall 的图像读写把采样号放进坐标的数组号一半，`pan_nir_lower_image_ms` 只在架构 9 以下运行，Bifrost 的降低有 4k 高度限制。

## 多重采样纹理的 UAV

DDI 的 UAV 没有多重采样维度：`D3D12DDIARG_CREATE_UNORDERED_ACCESS_VIEW_0002` 的联合只有 Buffer、Tex1D、Tex2D、Tex3D 四种。API 的 `D3D12_UAV_DIMENSION_TEXTURE2DMS` 与 `TEXTURE2DMSARRAY` 到驱动一侧都是 `Tex2D`，采样数由资源决定。

- 建资源：多重采样且带 `ALLOW_UNORDERED_ACCESS` 时，用途加上存储，采样数按带存储用途的口径核对；格式没有存储图像特性时拒绝并写出格式号。同时带 `ALLOW_DEPTH_STENCIL` 时按规范原文拒绝：允许无序访问的资源不能同时允许建深度模板视图。
- 建视图：资源采样数大于 1、DDI 描述是 `Tex2D` 时建成二维（数组）存储视图，`MipSlice` 必须为 0。多重采样图像只有一级 mip，非 0 没有对应的子资源，拒绝并写出资源、字段与原值。`PlaneSlice` 照普通二维 UAV 的规则。每次建这类视图写一行详细日志，写出资源、`ResourceDimension`、`MipSlice`、`FirstArraySlice`、`ArraySize`、`PlaneSlice`、采样数与建出的视图类型、层范围，供开发板核对运行时交来的取值。
- 清除：整张清除经 `cmd_clear_color_image` 清子资源范围的全部采样，一条命令清掉每个采样；带矩形时开一个与资源采样数相同的小通道，用清除附件清矩形内每个采样，与非多重采样的矩形清除同一条路。通道的采样数由附件视图的图像取，视图参数不含采样数；矩形越界的部分不交，详细日志写出 `samples`。API 与 DDI 的 UAV 清除入口都带 `NumRects` 与 `pRects`，矩形不限于 `ClearView`。

## 高级纹理操作的覆盖

1079 的两项在可转换格式实现后按缺省开关都回答真。语料覆盖下列变体，全部在 Mali 上编成非空二进制，未查到与规范语义不符之处或真后端拒绝：

- 16 位与 64 位原始 gather。64 位的原始 gather 由两次 32 位 gather 拼出。
- 立方体与二维数组的 `SampleCmpLevel`。
- 三维 `Load` 与二维数组 `SampleLevel` 的可编程偏移。低 4 位按有符号数取，范围为 `[-8, 7]`。
- 有符号整数纹理的采样，边框色按 32 位原值写。

带 `Clamp` 参数的采样不在实现范围：PanVK 不报 `shaderResourceMinLod`，翻译库声明 `MinLod` 能力，能力检查拒绝并写原因。dxc 的 `-dumpbin` 显示这类着色器带平铺资源特性位，按 D3D 的规定属平铺资源层级 2，本驱动的 `TiledResourcesTier` 为 0，归平铺资源一侧。[参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_7_Advanced_Texture_Ops.md:60-313]

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两项特性随扩展报告启用，四元组控制依赖最大重汇合 | `VK_KHR_shader_quad_control` 依赖 `VK_KHR_shader_maximal_reconvergence`；不满足依赖时启用会被 `vk_device_init` 拒绝 | 只启用四元组控制 | Vulkan 的扩展依赖 |
| 1079 两项与 1004 自检共用一个取值函数 | 自检要按运行时实际收到的取值核对；两处各算一次会出现"自检通过、回答不一致" | 两处各写一份条件 | 本模块的选择 |
| 可写多重采样纹理把高级纹理操作当前提 | dxc 给多重采样纹理的写入同时置两个特性位，运行时逐位核对；只报前者时写入一律被拒，能力位与实际不符 | 按规范只看多重采样存储图像报真（只读与原子访问可用，写入被拒） | 本机 dxc 1.8.2502 与 1.9.0.5512 的 `-dumpbin`；`D3D12Core.dll` 的校验串 |
| 高级纹理操作把可转换格式当前提 | 规范把可转换格式当作前提；前提已满足，同一个函数回答真 | 只看 `maintenance8` 报真 | `HLSL_SM_6_7_Advanced_Texture_Ops.md` 的 "Capability Queries" |
| 存储图像采样数取彩色图像那一组 | 两组在 PanVK 上相同，取彩色图像一组与格式查询、建资源的口径一致 | 另取一组只给存储图像的采样数 | `panvk_get_sample_counts` |
| 多重采样 UAV 只收 `MipSlice` 0 | 多重采样图像只有一级 mip，运行时交来的非 0 没有对应子资源 | 把非 0 的 `MipSlice` 截成 0 | D3D12 的多重采样规则 |
| 多重采样 UAV 的矩形清除走与非多重采样同一条小通道 | 两者的差别只在通道的采样数；同一份矩形求交与附件清除代码，失败原因也在一处 | 另写一条多重采样的清除路径；跳过矩形清除 | WDK 的 UAV 清除入口带 `NumRects` 与 `pRects`；`cmd_clear_attachments` 在多重采样附件上清每个采样 |
