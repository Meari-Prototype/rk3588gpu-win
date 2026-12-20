# 图形资源访问降低的设计

上级：[图形资源访问降低与绑定层级 2](README.md)。

图形各阶段的着色器经翻译库声明资源，本模块把每一项资源映射到根签名的绑定。本文件写映射规则的可见性匹配、资源到绑定的映射与拒绝，以及翻译回调的接线。缓冲类的映射表与四套布局的取值、辅助数组的字节位置归[资源访问降低（计算）](../../shaders/resource-lowering/design.md)；同一篇的"接线"写计算侧的回调与推常量的三段。

## 映射函数

映射规则写成纯函数头 mesa 的 `src/panfrost/d3d12/d3d12_dxil_bindings.h` 的 `d3d12_dxil_bindings_map`：输入根签名与翻译库交给重映射回调的一项资源（阶段、种类、类别、空间、寄存器、范围大小、对齐、有无计数器），输出翻译库的绑定，或一条写出对象、字段与取值的原因。计算与图形共用这一个函数。函数不分配内存、不写日志，调用方把原因写进日志。

## 可见性与阶段

D3D12 的根参数与静态采样器各带一个 `ShaderVisibility`：`ALL`（0）、顶点（1）、外壳（2）、域（3）、几何（4）、像素（5）、放大（6）、网格（7）`[SDK: um/d3d12umddi.h:1323-1333]`。翻译库的阶段与这些可见性一一对应（`d3d12_dxil_bindings_stage_visibility`）。

- 计算阶段不看根参数的可见性：D3D12 对计算管线忽略 `ShaderVisibility`，全部根参数与静态采样器参与匹配。
- 其余阶段只匹配可见性为 `ALL` 或与本阶段对应的根参数与静态采样器。
- 同一空间与寄存器在两个阶段各有一个根参数时，各阶段命中自己的那一个。
- 可见性不符导致没有根参数覆盖时，拒绝的原因写出阶段（编号与名字）与命中参数的下标、可见性；静态采样器同理。
- 可见性取 8 不是 DDI 的取值：建根签名时按"ALL (0) .. MESH (7)"核对并拒绝，映射函数不会见到。

## 资源到绑定

| 资源 | 映射 |
|---|---|
| 缓冲类（CBV，原始与结构化缓冲、类型化缓冲的 SRV 与 UAV） | 照[资源访问降低（计算）](../../shaders/resource-lowering/design.md)的"映射表"：根常量、根描述符、第 0 套 0 号绑定的堆与第 2 套的辅助数组 |
| 纹理（`TEXTURE_1D` ～ `TEXTURE_CUBE_ARRAY`，含多重采样、数组与反馈纹理） | 只经描述符表映射到第 0 套 0 号绑定的堆：`descriptor_type` 留 `IDENTITY`，不填 `offset_binding` 与 `counter_binding` |
| 表内采样器 | 第 1 套 0 号绑定的堆：`root_constant_index` 是表偏移所在的根常量字，`heap_root_offset` 是"范围在表内的起点 +（寄存器号 − 范围的起始寄存器）" |
| 静态采样器 | 第 3 套，绑定号是它在根签名里的序号，`use_heap` 为假；先于描述符表匹配 |

- 反馈纹理（`FEEDBACK_TEXTURE_2D` 与 `FEEDBACK_TEXTURE_2D_ARRAY`）与同寄存器 UAV 纹理经过同一条路径，理由见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"着色器一侧的降低与前提"。
- 纹理不能落在根常量与根描述符上：D3D12 的根描述符只收缓冲。纹理命中可见性相符的根描述符时写原因拒绝；根常量只收 CBV 类，CBV 类的纹理在种类核对处拒绝（"a CBV is not a constant buffer"）。
- 静态采样器的绑定号即序号：第 3 套的绑定 i 就是根签名里第 i 个静态采样器（声明次序，从 0 起），着色器按序号直接取，不用堆。第 3 套的套号在 mesa 的 `src/panfrost/d3d12/d3d12_bind_layout.h`（`D3D12_BIND_SET_STATIC_SAMPLERS`），布局在 PanVK 一侧建立，随根签名建拆，根签名没有静态采样器时为空。集合由根签名建立：建立时把每个静态采样器经 `d3d12_static_sampler_encode` 编成 32 字节硬件描述，写进一块 N × 32 字节的内嵌 GPU 内存，再经后端表建第 3 套外部集合（规则与失败收尾见[根签名](../../binding/root-signature/design.md)的"静态采样器集合"）；命令列表一侧换根签名之后经 `d3d12_root_signature_static_sampler_set` 取集合的指针把第 3 套重新绑定。
- 翻译库对采样器只读 `set` 与 `binding`，`descriptor_type` 保持清零的 `IDENTITY`。
- 匹配次序：静态采样器（只对采样器类）、根常量（只有 CBV 类）、根描述符、描述符表，与计算路径一致。静态采样器与描述符表的 `SAMPLER` 范围覆盖同一空间与寄存器时，静态采样器生效。
- 四套描述符集的套号与取值：第 0 套、第 1 套、第 2 套见[资源访问降低（计算）](../../shaders/resource-lowering/design.md)的"四套布局的取值"；第 3 套的套号与绑定号在这里定，布局的取值归 PanVK 一侧的布局建立，集合的建立与销毁归根签名（上一条）。

## 拒绝

映射函数拒绝以下情形，原因串写出对象（`resource` 或 `root signature`）、字段与取值：

| 情形 | 原因里的字段 |
|---|---|
| 纹理命中根描述符 | 类别、种类、空间、寄存器、根参数的下标与可见性 |
| 可见性不符导致没有根参数覆盖 | 没有覆盖的全部字段，另写阶段（编号与名字）与命中参数（或静态采样器）的下标、可见性 |

其余拒绝（没有根参数覆盖、寄存器越过范围终点、着色器里的数组放不下、类别与种类不符、带计数器的根描述符）与计算路径相同，见[资源访问降低（计算）](../../shaders/resource-lowering/design.md)的"拒绝"。

## 接线

图形阶段的资源经 `d3d12_shader_dxil_translate_gfx`（mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c`）进入映射：四个重映射回调把翻译库在绑定里给出的阶段（`dxil_spv_d3d_binding.stage`，翻译库按入口的执行模型填）与这项资源交给 `d3d12_dxil_bindings_map`，命中时把绑定复制进翻译库的输出结构——SRV 与 UAV 填各自的 `buffer_binding`（纹理的 `descriptor_type` 留 `IDENTITY`）、CBV 填整份 `dxil_spv_cbv_vulkan_binding`、采样器填 `sampler` 那一份；被拒时写一行 `remap failed: <原因>` 日志并让翻译停下，原因成为这次翻译的第一条错误。图形入口与计算入口共用同一套选项与推常量设置；回调安装之后另按变体键装两阶段的位置号回调（见[图形阶段编译](../stage-compile/design.md)的"图形两阶段的翻译入口"）。

- 本段不处理的系统值仍在解析之后、转换之前拒绝（白名单见[图形阶段编译](../stage-compile/design.md)的"不支持的写法与识别"，像素白名单的扩充归 `D12-GSH-PSSV`）；资源没有预先拒绝这道门，转换时的映射是唯一判断。
- 映射失败的返回码与原因照计算路径：图形管线状态按 `unsupported` 区分，资源映射失败不置 `unsupported`，回 `E_INVALIDARG`（`d3d12_pipeline_gfx.c` 的翻译失败与 `d3d12_pipeline.c` 的计算路径同一口径）。
- 资源个数由翻译时的四个回调在映射成功时按类别累计，顶点与像素的语料与计算语料走同一份回调。
- 类型化 UAV 的无格式读打开（翻译选项 `TYPED_UAV_READ_WITHOUT_FORMAT`）：PanVK 的 v10 报告 `shaderStorageImageReadWithoutFormat` 为真，内部逻辑设备的启用特性表按报告取交集后打开；与参考实现的设法一致——设备报告该能力时打开（`[参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:1055-1063]`）。其余翻译选项的设法见[资源访问降低（计算）](../../shaders/resource-lowering/design.md)与[DXIL 转 NIR](../../shaders/dxil-to-nir/design.md)的"选项"。

## 最小 LOD

D3D12 的 SRV 带 `ResourceMinLODClamp`：取样实际用到的 mip 级被钳在下界上。`0.0f` 表示全部 mip 级都可访问；正值 v 把可访问的 mip 级钳在 `[v, MipLevels-1]`。各 SRV 结构（`D3D12_TEX1D_SRV` 到 `D3D12_TEXCUBE_ARRAY_SRV`）都带这个字段 `[SDK: um/d3d12.h:3331-3389]`，SDK 头对它没有注释，取值范围与正值的含义按官方 API 文档 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_tex2d_srv]`。

着色器不做钳制：钳制写在纹理视图的硬件描述里（Valhall 纹理描述的 Minimum LOD，钳的是计算得到的 LOD），本段的映射与编译路径不改取样指令。取样的隐式 LOD、偏置与各向异性过滤因此按硬件原样计算。换算、取值域与越界的处理见[纹理视图的设计](../../textures/texture-views/design.md)的"最小 LOD"；做法与 vkd3d-proton 相同 `[参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5786-5812]`。

## 绑定层级 2

1006 的 `ResourceBindingTier` 回答 2，`ResourceHeapTier` 回答 2。层级 2 相对层级 1 的差别有两处：

- 描述符上限不再按每阶段的固定个数（14 个 CBV、128 个 SRV、64 个 UAV、16 个采样器）计算，而是整个着色器可见描述符堆。本驱动的资源映射按堆下标进整个堆（"资源到绑定"），1082 的三个堆上限也按整个堆回答，与层级 2 一致。
- SRV 与采样器堆里由根签名覆盖、但应用没有填写的项可以留空，着色器读这些位置要得 0；CBV 与 UAV 堆仍要求全部填写。

留空项读到 0 由内部逻辑设备的 `nullDescriptor` 特性保证：PanVK 的 `robust_descriptors` 与描述符降低的 `null_descriptor_support` 都取 `dev->vk.enabled_features.nullDescriptor`；内部设备的启用特性表按物理设备报告取交集建立，计算、图形两条编译路径与绘制读的是同一份。PanVK 的物理设备能力报告（`panvk_vX_physical_device.c`）在 `PAN_ARCH >= 10` 时恒报告这一项，本前端编出的三个架构（10、12、13）都在这一侧。

能力回答是纯函数，无法获得设备对象，因此按 GPU 号换算的架构号推断这一位；内部设备没有启用 `nullDescriptor` 时回答层级 1 并写一行原因，避免在没有空描述符时声称支持层级 2。推断的理由、与内部启用特性表的关系见[能力回答的设计](../../loading/caps/design.md)的"1006 与绑定层级 2"，回答行与原因行见[接口](reference.md)的"绑定层级 2"。

运行时对绑定层级的核对见[能力回答的平台事实](../../loading/caps/platform.md)的"1082 回答的核对"：等级 12_0 及以上才要求层级 2。本驱动报的最终等级不高于 11_1（不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1）；开关只向下截断），都低于 12_0；回答 2（等级 11_1 时按[资源绑定层级 3](../../sm6/binding-tier3/README.md)的判定可为 3）不与这些核对冲突，也不放宽运行时的任何判定。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 映射函数收全部阶段，计算与图形共用 | 计算阶段的回答不变（按 `ALL`）；图形阶段加可见性过滤即可 | 图形另写一份映射函数 | `[推断]` |
| 纹理进堆，`descriptor_type` 留 `IDENTITY` | 堆里的纹理按 D3D12 语义是图像，翻译库按种类建图像变量；纹理不用偏移与计数器，不填辅助数组的两个绑定 | 纹理另用一套绑定 | `[推断]` |
| 静态采样器进第 3 套，绑定号即序号 | 推常量布局与前三套不变，计算与图形同一做法；运行时的内部空根签名没有静态采样器，建设备时不多分配 | 设备级去重池（推常量末尾加"池内起点"字，计算已定的布局两侧都要改） | `[推断]` |
| 静态采样器先于描述符表匹配 | 静态采样器不占堆内下标，与堆的内容无关；先匹配使同名号的表内采样器不再从堆取 | 先扫描述符表 | `[推断]` |
| 最小 LOD 在纹理描述里钳制，着色器不改 | 硬件描述有 Minimum LOD 字段，钳的是计算得到的 LOD；在着色器里把取样改成显式 LOD 会使偏置算两次、各向异性退化 | NIR pass 把取样改成钳过的显式 LOD | `[参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:5786-5812]` |
| 1006 的资源绑定层级按内部设备是否启用 `nullDescriptor` 回答 | 层级 2 允许 SRV 与采样器堆的留空项读到 0，这一点只有空描述符能保证；没有它时回答层级 1 | 一律回答层级 2，或按驱动等级硬编码 | [能力回答的设计](../../loading/caps/design.md)的"1006 与绑定层级 2" |

## 术语

术语见 [README.md](README.md) 的术语表与[资源访问降低（计算）](../../shaders/resource-lowering/README.md)的术语表。
