# SM 6.7 的参考

上级：[SM 6.7](README.md)。设计见 [design.md](design.md)；单测与探针见 [testing.md](testing.md)。

## 1079 的字段

结构是 `D3D12DDI_OPTIONS_DATA_0093`，两个 `BOOL`，8 字节 [SDK: um/d3d12umddi.h:11254-11263]。

| 字段 | 条件 | 本驱动回答 | 假时写出的原因 |
|---|---|---|---|
| `AdvancedTextureOpsSupported` | 最高档不低于 6.7；`maintenance8` 已启用；1077 的 `RelaxedFormatCastingSupported` 为真 | 真 | `pfnGetCaps: Type=1079 AdvancedTextureOpsSupported=FALSE: RelaxedFormatCastingSupported (type 1077) is answered FALSE, and the D3D12 specification treats relaxed format casting as a prerequisite for advanced texture operations` |
| `WriteableMSAATexturesSupported` | 最高档不低于 6.7；`shaderStorageImageMultisample` 已启用；存储图像采样数掩码覆盖彩色图像采样数掩码；`AdvancedTextureOpsSupported` 为真 | 真 | `pfnGetCaps: Type=1079 WriteableMSAATexturesSupported=FALSE: AdvancedTextureOpsSupported is answered FALSE, and the D3D12 runtime rejects every pipeline state whose shader stores to an RWTexture2DMS: the compiler marks TextureStoreSample with the shader feature flags 0x40000000 (writeable MSAA textures) and 0x20000000 (advanced texture ops)` |

- 不满足的是哪一条，原因行就写哪一条：
  - 最高档低于 6.7：`...FALSE: the D3D12 runtime requires shader model 6.7 for this field, the shader model is <x.y>`。
  - 没有 `maintenance8`：`...FALSE: the Vulkan driver does not enable maintenance8, which allows the variable-offset texture access this field covers`。
  - 采样数不覆盖：`...FALSE: the storage image sample counts 0x<a> do not cover the color sample counts 0x<b>, a multisampled texture the application can create may need an unordered access view`。
- 1077 是 `D3D12DDI_OPTIONS_DATA_0090`，一个 `BOOL`，4 字节 [SDK: um/d3d12umddi.h:11127-11136]。`caps_relaxed_format_casting` 一处判断，1077 的回答与 1079 的 `AdvancedTextureOpsSupported` 都调它；可转换格式已实现，缺省回答真，单测的设置函数可置假。
- 可写多重采样纹理按上表次序判，前三条都满足而高级纹理操作为假时写表中那一行。
- 回答行：`pfnGetCaps: Type=1079 DataSize=8 answer=AdvancedTextureOpsSupported=TRUE WriteableMSAATexturesSupported=TRUE`。原因行仅写第一次，此后仅计数。
- 两项与 1004 自检共用 `caps_options_6_7_values`；运行时在最高档低于 6.7 而任一位为真时以 `0x887A0020` 终止建设备。

## 翻译与 SPIR-V

| 输入 | 条件 | 产物 |
|---|---|---|
| `QuadAny`、`QuadAll`（`cs_6_7`） | 四元组控制真、最大重汇合真 | `SPV_KHR_quad_control`、`OpGroupNonUniformQuadAnyKHR` 与 `OpGroupNonUniformQuadAllKHR` |
| 同上 | 两项假 | 没有 `SPV_KHR_quad_control`；`QuadAny` 退回四元组广播拼出的辅助函数（`OpFunctionCall`） |
| 带 `[WaveOpsIncludeHelperLanes]` 的像素着色器 | 四元组控制真、最大重汇合真 | `SPV_KHR_maximal_reconvergence` 与执行方式 `MaximallyReconvergesKHR`；另有 `RequireFullQuadsKHR`、`QuadDerivativesKHR` |
| 同上 | 两项假 | 只有整四元组与四元组导数的执行方式，没有最大重汇合 |

- 翻译选项 `DXIL_SPV_OPTION_QUAD_CONTROL_RECONVERGENCE`：`supports_quad_control` 与 `supports_maximal_reconvergence` 真、`force_maximal_reconvergence` 假；只在内部设备两项能力都启用时加。
- `DXIL_SPV_OPTION_STRICT_HELPER_LANE_WAVE_OPS` 不设，缺省为真；不带属性的像素着色器按 D3D12 的缺省排除辅助线程。

## 多重采样纹理的 UAV

DDI 的 UAV 没有多重采样维度：`D3D12DDIARG_CREATE_UNORDERED_ACCESS_VIEW_0002` 的联合只有 Buffer、Tex1D、Tex2D、Tex3D 四种 [SDK: um/d3d12umddi.h:1150-1170]。API 的 `D3D12_UAV_DIMENSION_TEXTURE2DMS` 与 `TEXTURE2DMSARRAY` 到驱动一侧都是 `Tex2D`，采样数由资源的 `SampleDesc.Count` 决定。

| 阶段 | 规则 | 拒绝时写出的原因（节选） |
|---|---|---|
| 建资源 | 多重采样且带 `ALLOW_UNORDERED_ACCESS` 时用途加存储，采样数按带存储用途的格式查询核对 | `Format <格式号> has no storage image feature: a multisampled texture with ALLOW_UNORDERED_ACCESS needs a storage image view, and the format query with the storage usage reports no sample counts for it` |
| 建资源 | 同时带 `ALLOW_DEPTH_STENCIL` 时拒绝 | `combines ALLOW_DEPTH_STENCIL and ALLOW_UNORDERED_ACCESS: resources that enable unordered access cannot also allow creation of depth stencil views` |
| 建 UAV 视图 | 资源采样数大于 1 时 `MipSlice` 必须为 0 | `MipSlice <值> is not 0 on a UAV of a multisampled texture: a multisampled image has one mip level` |
| 清除 | 整张清除清全部采样 | — |
| 清除 | 带矩形时开一个与资源采样数相同的小通道，清矩形内每个采样 | `d3d12_cmd_clear_texture_color_attachment` 不成立时：`<入口>: command list <指针>: descriptor index <下标>: view format <格式号> of resource <指针> (format <格式号>) has no color attachment feature, the rect clear of <m> rect(s) is skipped, the whole-view clear still works` |

- 视图的层范围与 `PlaneSlice` 与普通二维 UAV 相同。
- 每次建多重采样 UAV 视图写一行详细日志，原文形如 `d3d12_texture_view_image_params: resource <指针>: multisampled UAV view: ResourceDimension=<值>, MipSlice=<值>, FirstArraySlice=<值>, ArraySize=<值>, PlaneSlice=<值>, samples <n>, image view type <值>, view layers <起点>+<个数>`。这一行的原文与取值上板核对时确认。
- 矩形清除成功时写一行详细日志：`<入口>: command list <指针>: descriptor index <下标>: texture <指针> mip <m> layers <起点>+<个数> samples <n> cleared in a single-attachment pass: <k> rect(s), class <类>`；通道的采样数由附件视图的图像取，视图参数不含采样数。
- 整张清除走 `cmd_clear_color_image`，覆盖子资源范围的每个采样，与 `ClearUnorderedAccessView*` 对多重采样 UAV 的语义相同。

## PanVK 的属性与采样数

| 项 | 取值 | 依据 |
|---|---|---|
| `shaderStorageImageMultisample` | `PAN_ARCH >= 10` | `panvk_vX_physical_device.c` |
| `storageImageSampleCounts` | `PAN_ARCH >= 10` 取彩色图像那一组（`panvk_get_sample_counts`），架构 9 及以下为 1 倍 | 同文件 |
| 存储图像视图的采样数 | 描述符带视图的采样数，Valhall 用二维维度加采样数 | `pan_storage_texture_emit` |
| `shaderQuadControl`、`shaderMaximalReconvergence` | 恒真；扩展分别随 Vulkan 1.1 与 1.2 报告 | `panvk_vX_physical_device.c` |

- 开发板上 v10 的彩色图像采样数掩码是 1 倍与 4 倍（`0x5`），存储图像采样数与它相同，因此可写多重采样纹理回答真。
