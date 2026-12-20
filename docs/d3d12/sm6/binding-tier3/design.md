# 绑定层级 3 与动态资源的设计

本文件写资源绑定层级的判定次序与理由、按架构号取的表值、根签名的两个直接索引标志、`ResourceDescriptorHeap` 与 `SamplerDescriptorHeap` 的堆映射，以及上传时缺少对应堆的处理。字段、标志常量与日志行原文见 [reference.md](reference.md)；单测与上板核对项见 [testing.md](testing.md)。

## 三个层级的差别

1006 的 `ResourceBindingTier` 取值 1、2、3（本驱动不报 4，那需要 GPU 时间线上的描述符复制）。层级之间按规范的两张表分：

- CBV 的个数：层级 1 与 2 是每阶段 14 个，层级 3 是整个堆。
- UAV 的个数：层级 1 是全部阶段合计 64 个（功能等级 11 上是 8 个），层级 2 是 64 个，层级 3 是整个堆。
- SRV 与采样器的个数：从层级 2 起是整个堆，采样器在层级 2 与 3 上都是 2048 个。
- 留空的项：层级 1 要求全部堆项在着色器执行前填写；层级 2 只对 CBV 与 UAV 堆要求填写，SRV 与采样器堆里由根签名描述符表覆盖的项可以留空；层级 3 没有这条限制 [网页: https://learn.microsoft.com/en-us/windows/desktop/direct3d12/hardware-support]。功能等级的门槛是层级 1、2 要求 11.0 以上，层级 3 要求 11.1 以上 [网页: https://learn.microsoft.com/en-us/windows/desktop/direct3d12/hardware-support]；规范的层级表同样标着 Tier 3 的 `FL 11.1+` [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:1095]。

本驱动的堆按层级 3 的形状建：第 0 套一个可变类型绑定，个数 1,000,000，带 `UPDATE_AFTER_BIND` 与 `PARTIALLY_BOUND`，着色器按下标取任一项（见[资源访问降低](../../shaders/resource-lowering/design.md)的"四套布局的取值"）。因此层级 3 在映射上不需要新结构，要核对的是 Vulkan 一侧的特性与每阶段上限。

## 判定次序与理由

判定是纯函数，收在 `src/panfrost/d3d12/d3d12_caps_rules.h`，不引 Vulkan 头、不读设备对象、不写日志。输入是 `struct d3d12_caps_bind_tier_inputs`，输出层级与第一个不满足的条件名（按 Vulkan 字段名书写）。

| 次序 | 条件 | 不满足时 |
|---|---|---|
| 1 | `nullDescriptor` | 返回 1，条件名 `nullDescriptor` |
| 2 | 驱动等级不低于 `11_1` | 返回 2，条件名 `featureLevel 11_1` |
| 3 | `mutableDescriptorType` | 返回 2，条件名 `mutableDescriptorType` |
| 4 | `descriptorBindingUniformBufferUpdateAfterBind` | 返回 2，条件名同名 |
| 5 | `descriptorBindingStorageBufferUpdateAfterBind` | 返回 2，条件名同名 |
| 6 | `descriptorBindingStorageImageUpdateAfterBind` | 返回 2，条件名同名 |
| 7 | `descriptorBindingStorageTexelBufferUpdateAfterBind` | 返回 2，条件名同名 |
| 8 | `descriptorBindingPartiallyBound` | 返回 2，条件名同名 |
| 9 | `maxPerStageDescriptorUpdateAfterBindUniformBuffers` 不小于 1,000,000 | 返回 2，条件名同名 |
| 10 | `maxPerStageDescriptorUpdateAfterBindStorageBuffers` 不小于 1,000,000 | 返回 2，条件名同名 |
| 11 | `maxPerStageDescriptorUpdateAfterBindStorageImages` 不小于 1,000,000 | 返回 2，条件名同名 |

- 层级 2 的条件是 `nullDescriptor`：层级 2 允许 SRV 与采样器堆里由根签名覆盖的项留空，着色器读到这些位置要读出 0，只有空描述符能保证。内部逻辑设备启用这一项之后，PanVK 的 `robust_descriptors` 与描述符降低的空描述符语义同时生效。
- 层级 3 的前提是功能等级 11_1：规范的层级表与硬件层级页都把层级 3 与功能等级 11_1 绑在一起。本驱动的逐项判定最高档是 11_1，但缺省上限 `11_0`（`D3D12_CAPS_LEVEL_DEFAULT`）把最终等级压到 11_0，因此其余各条都满足时回答 2；把上限改到 11_1 之后才回答 3。开关 `RK_D3D12_LEVEL` 只认 `core`、`generic`、`11_0`，取 `11_0` 或 `core` 时同样回答 2。
- 四条 `descriptorBinding*UpdateAfterBind` 与 `descriptorBindingPartiallyBound` 覆盖的是"CBV 与 UAV 的堆项可以留空、且在绑定之后改写"。`mutableDescriptorType` 让一套布局同时放缓冲与图像，与第 0 套的可变类型绑定对应。
- 三项每阶段上限对应层级 3 的"整个堆"：CBV、存储缓冲与存储图像各自的每阶段上限不小于描述符堆的建堆上限 1,000,000。取等号也视为满足。
- 不把层级 3 写死的另一个理由：vkd3d-proton 在建设备时就要求上面这些特性，因此它无条件报 3 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9314]；本驱动把条件写成判定，某项缺失时报 2 并写出是哪一项。

## 按架构号的表值

适配器一侧的能力回答取不到设备对象，因此按打开适配器时读到的 GPU 号换算出的架构号取表值，与 1006 的 `nullDescriptor` 一项同一做法。表值函数 `d3d12_caps_bind_tier_inputs_for_arch` 覆盖架构 10、12、13，三个架构共用一份取值：

| 字段 | 表值 | 来源 |
|---|---|---|
| `nullDescriptor` | 真 | PanVK 自 `PAN_ARCH >= 10` 报告 |
| `mutableDescriptorType` | 真 | PanVK 报告 |
| 四条 `descriptorBinding*UpdateAfterBind` | 真 | PanVK 报告 |
| `descriptorBindingPartiallyBound` | 真 | PanVK 报告 |
| 三项每阶段上限 | 1,048,576 | PanVK 的 `MAX_PER_SET` 取 `MAX_DESCRIPTORS`（`1 << 20`） |

- 三项上限取 1,048,576 而不是下限 1,000,000：PanVK 的每阶段上限来自描述符布局的上限宏，值是 `1 << 20`。它不低于整个堆的 1,000,000，判定按不小于整个堆取值。
- 其它架构号没有表值，函数返回假。能力回答在这种情形下不判层级 3，按 `nullDescriptor` 一项回答 1 或 2，另写一行原因说明架构号不明、层级 3 未判。
- 表值等于 PanVK 物理设备的实际报告由真后端单测逐字段核对：从假 kmod 设备（架构 10）读出这七项特性与三项上限，与表值比较。开发板未复测这一组，见"限制"。

## 两个直接索引标志

- `D3D12DDI_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`（`0x400`）与 `_SAMPLER_HEAP_DIRECTLY_INDEXED`（`0x800`）由根签名记下，查询函数 `d3d12_root_signature_heap_indexing` 返回两个本头常量的组合（视图 1、采样器 2），根签名为空时返回 0。
- 建成行的原文是 `pfnCreateRootSignature: root signature <地址> created, Version=<版本> (0x<取值>) NumParameters=<个数> NumStaticSamplers=<个数> Flags=0x<8 位> NodeMask=<掩码>, push-constant dwords=<占用>/64, private size=<字节数> bytes, heap_indexing=<none|views|samplers|views+samplers>, live=<存活数>`；`heap_indexing=` 在 `private size` 之后、`live` 之前，开发板上按这一项确认运行时交来的标志。
- 两个标志与 `D3D12DDI_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE`（`0x80`）同用时拒绝，返回 `E_INVALIDARG`：着色器模型 6.6 的动态资源不允许本地根签名带这两个标志 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:100-101]。三个根签名版本按同一规则处理。原因行写出 `Flags` 的完整取值与命中的标志名。
- 不按设备的绑定层级或着色器模型拒绝这两个标志：运行时在着色器与根签名的校验里已核对过配套关系 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:130-138]，驱动只在映射与上传两处按标志决定行为。

## 堆映射

翻译库为 `ResourceDescriptorHeap[i]` 与 `SamplerDescriptorHeap[i]` 各调一次重映射回调，交来的 `register_space`、`register_index`、`range_size` 三项都是 `UINT32_MAX` [参考: ext-src/dxil-spirv/dxil_converter.cpp:3447-3560]。映射函数在入口先判这三项，命中时不再匹配根参数，改为映射到堆本身：

| 类别 | 套与绑定 | 其余字段 |
|---|---|---|
| CBV、SRV、UAV（视图堆） | 第 0 套 0 号 | `bindless.use_heap = TRUE`、`heap_root_offset = 0`、`root_constant_index = UINT32_MAX` |
| 采样器 | 第 1 套 0 号 | 同上 |
| 表内 SRV 与 UAV 的辅助数组 | 第 2 套 0 号 | `descriptor_type` 为 `SSBO` |
| 带计数器 UAV 的计数器 | 第 2 套 0 号 | `descriptor_type` 留 `IDENTITY` |

- 堆内偏移为 0、`root_constant_index` 为 `UINT32_MAX`：堆里的下标由着色器计算得出，没有常量偏移可加；翻译库对 `root_constant_index` 为 `UINT32_MAX` 的一项不加推常量 [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_resources.cpp:839-857]。这与 vkd3d-proton 的写法相同 [参考: ext-src/vkd3d-proton/libs/vkd3d-shader/dxil.c:84-90]。
- 描述符类型照"堆里的描述符类型"表：常量缓冲 `UBO`，原始与结构化缓冲 `SSBO`，类型化缓冲 `TEXEL_BUFFER`；纹理留 `IDENTITY` 且不填辅助数组，与表内纹理一致。
- 辅助数组与计数器绑定填在对应结构里（SRV 的 `offset_binding`、UAV 的 `offset_binding` 与 `counter_binding`），都指向第 2 套 0 号绑定。偏移数组是一个普通 SSBO，不在描述符堆里（`bindless.use_heap` 为假，堆内偏移与根常量字为 0）；它按视图堆的下标排列，每个下标 32 字节，翻译库用资源自己在视图堆里的下标取其中一项。计数器绑定按翻译库的要求随缓冲绑定标为堆绑定（`bindless.use_heap` 为真，堆内偏移与根常量字与缓冲绑定相同），类型留 `IDENTITY`，翻译库按同一下标从辅助数组取计数器地址。字节位置与读法见[资源访问降低](../../shaders/resource-lowering/design.md)的"辅助数组的字节位置"与"翻译库在堆模式下怎样读辅助数组"。
- 根签名缺对应标志时拒绝：视图类要求 `0x400`，采样器要求 `0x800`。原因串写出类别、种类、三项 `0xffffffff` 取值、资源来自哪个堆（`ResourceDescriptorHeap` 或 `SamplerDescriptorHeap`）、根签名的 `Flags` 与要求的标志名。输出清零。
- 规范把缺标志定为着色器与根签名的校验失败 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:130-138]。vkd3d-proton 在标志缺席时仍可能加堆绑定 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:498-511]；本驱动拒绝并写原因，因为驱动收到这种组合说明运行时的核对被绕过，写出原因比静默放行更易排查。
- 反馈纹理等原有的拒绝情形照旧适用，不因为命中堆项而改变。

## 上传时缺少对应的堆

上传入口在绑堆与推常量之前查当前根签名的两个标志。带视图位而 CBV/SRV/UAV 堆为空时写一行原因，带采样器位而采样器堆为空时写另一行；对象是根状态地址、根签名地址与 `Flags` 的取值。上传继续，返回值不变。同一原因只写第一次。

理由：规范只规定 `SetDescriptorHeaps` 须在设根签名之前调用 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:146-151]，没有规定缺少堆时驱动返回错误。空套由 PanVK 现有的资源表检查让命令缓冲出错；这一行让日志里能看到是哪一个根签名带标志而没有对应的堆。

## 限制

- 层级 3 要求功能等级 11_1。功能等级 11_1 的逐项判定已实现（判到 11_1）；缺省上限 `11_0` 把最终等级压到 11_0，因此本驱动现回答 2。把 `D3D12_CAPS_LEVEL_DEFAULT` 改到 11_1 之后，判定函数本身不加新条件，1006 随驱动等级回答 3。
- 运行时不核对"资源绑定层级 3 要求功能等级 11_1"：开发板现装的 ARM64 `D3D12Core.dll` 10.0.26100.9457 对 `ResourceBindingTier` 只核对不小于 1 与不大于 3，没有功能等级条件（静态反汇编）。因此平台的这一条按规范判定，不按运行时的核对；运行时侧的事实见[运行时对能力的查询](../../loading/caps/platform.md)。
- 三项每阶段上限与七项描述符特性取自 PanVK 的报告与假 kmod 设备（架构 10）的实测，开发板未复测。开发板上用 `vulkaninfo` 或详细档建设备日志读到不同的值时，表值按开发板实测改，并作为单测的真实输入。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 层级 3 的条件写成纯函数，输入与输出都不含 Vulkan 头 | 适配器一侧只有一个调用点，单测能逐条覆盖条件与次序；与着色器模型的判定、视口号与层号的判定同一形式 | 在 1006 的回答函数里按架构号直接判断层级 | [推断] |
| 层级 3 要求功能等级 11_1 | 规范与硬件层级页都把层级 3 与 11_1 绑定；运行时不核对也不能降低规范的要求 | 只按 Vulkan 特性回答 3 | [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:1095]；[网页: https://learn.microsoft.com/en-us/windows/desktop/direct3d12/hardware-support] |
| 三个架构共用一份表值 | 七项特性在架构 9 以上都报告，三项上限都取 `1 << 20`；某一代分叉时按架构拆开 | 每个架构各写一份相同的表 | `panvk_vX_physical_device.c`、`panvk_descriptor_set_layout.h` 的按架构分支 |
| 上限按不小于 1,000,000 判断，不按 1,048,576 | 判据是层级 3 的"整个堆"（1,000,000）；PanVK 报得更高不改变结论 | 要求等于 PanVK 的实际最大值 | [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:1097-1109] |
| 缺标志时拒绝并写原因 | 规范把缺标志定为校验失败；驱动的拒绝让被绕过的运行时校验在日志里可见 | 照 vkd3d-proton 在标志缺席时仍加堆绑定 | [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:130-138] |
| 上传时缺堆只写原因、不拒绝 | 规范只规定调用次序，没有规定驱动的返回；空套由 PanVK 的资源表检查让命令缓冲出错 | 上传返回 `E_INVALIDARG` | [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:146-151] |
| 堆映射在入口先判三项 `UINT32_MAX` | 翻译库交来的动态资源项不参与根参数匹配；先判可以保持已有映射的匹配次序与结果 | 让堆项按普通表项匹配，靠没有根参数覆盖来拒绝 | [参考: ext-src/dxil-spirv/dxil_converter.cpp:3529-3532] |
