# 资源访问降低的接口

上级：[资源访问降低](README.md)。设计与理由见 [design.md](design.md)。

两个入口声明在 mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_shader.h`）的"着色器"一节，实现在 `src/panfrost/vulkan/panvk_d3d12_shader.c`。调用方是 D3D12 前端（设备建成之后的第五步与计算管线状态）。当前只有单测直接调用。

## `panvk_d3d12_internal_binding_layouts_create`

| 参数 | 含义 |
|---|---|
| `device` | 内部逻辑设备。不可为空 |
| `out_layouts` | 交出四套布局的句柄。不可为空 |

| 返回 | 条件 |
|---|---|
| `VK_SUCCESS` | 四套都建成，四个句柄已填好 |
| `VK_ERROR_INITIALIZATION_FAILED` | 参数为空；或 `GetDescriptorSetLayoutSupport` 不接受其中一套。已建出的套按相反次序收回 |
| 建布局的 `VkResult` | `CreateDescriptorSetLayout` 失败，原样返回；已建出的套按相反次序收回 |

## `panvk_d3d12_internal_binding_layouts_destroy`

`device` 或 `layouts` 为空时什么也不做。否则对四个非空的句柄各调一次 `DestroyDescriptorSetLayout`，并把结构里的句柄清成 `VK_NULL_HANDLE`。重复销毁没有第二次效果。销毁要在拆内部逻辑设备之前。

## 四套布局的取值

| 项 | 第 0 套 | 第 1 套 | 第 2 套 | 第 3 套 |
|---|---|---|---|---|
| 绑定号 | 0 | 0 | 0 | 0～2031 |
| 描述符类型 | `VK_DESCRIPTOR_TYPE_MUTABLE_EXT`（1000351000） | `VK_DESCRIPTOR_TYPE_SAMPLER`（0） | `VK_DESCRIPTOR_TYPE_STORAGE_BUFFER`（7） | `VK_DESCRIPTOR_TYPE_SAMPLER`（0） |
| 个数 | 1,000,000 | 4080 | 1 | 每个绑定 1 个（2032 个绑定） |
| 阶段标志 | `VK_SHADER_STAGE_ALL` | 同上 | 同上 | 同上 |
| 绑定标志 | `UPDATE_AFTER_BIND`、`PARTIALLY_BOUND`、`VARIABLE_DESCRIPTOR_COUNT`（0xd） | 同上 | 0 | 0 |
| 布局标志 | `VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT`（0x2） | 同上 | 0 | 0 |

- 第 0 套的可变类型表按这个次序给：`UNIFORM_BUFFER`、`STORAGE_BUFFER`、`UNIFORM_TEXEL_BUFFER`、`STORAGE_TEXEL_BUFFER`、`SAMPLED_IMAGE`、`STORAGE_IMAGE`。
- 前两套的 1,000,000 与 4080 是布局允许的最大个数；实际个数在建描述符集时给出。
- 第 3 套是静态采样器集合：绑定 i 是根签名里第 i 个静态采样器，绑定 i 的描述符在集合内存第 i × 32 字节，集合按根签名的静态采样器个数建，取值与位置的理由见 [design.md](design.md) 的"四套布局的取值"与"第 3 套的描述符位置"。
- PanVK 的布局上限：每个描述符 32 字节；Valhall 可用 7 套，每套最多 2^24 个描述符；变长绑定的最大个数由 `GetDescriptorSetLayoutSupport` 的 `maxVariableDescriptorCount` 回（这里为 2^24）。

## 辅助数组的字节位置

第 2 套 0 号绑定的 SSBO，每个堆内下标 32 字节：

| 字节 | 内容 |
|---|---|
| 0～7 | 原始与结构化缓冲视图的字节偏移与字节大小（两个 32 位，缓冲视图写入 `{0, 视图字节数}`；翻译库只为步长不是 4 的倍数的结构化缓冲读它） |
| 8～15 | 类型化缓冲视图的元素偏移与元素个数（两个 32 位） |
| 16～23 | UAV 计数器的 64 位地址 |
| 24～31 | 保留 |

两个翻译库选项的取值与单位（8 字节）：

| 选项 | 字段 | 取值 |
|---|---|---|
| `BINDLESS_OFFSET_BUFFER_LAYOUT` | `untyped_offset` | 0（第 0 字节） |
| 同上 | `typed_offset` | 1（第 8 字节） |
| 同上 | `stride` | 4（每下标 32 字节） |
| `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` | `element_stride` | 4（每下标 32 字节） |
| 同上 | `element_offset` | 2（第 16 字节） |

这两个选项在 `src/panfrost/d3d12/d3d12_shader_dxil.c` 里随每次翻译设进转换器，取值来自 `src/panfrost/d3d12/d3d12_dxil_bindings.h` 的 `D3D12_DXIL_BINDING_AUX_LAYOUT_UNTYPED`、`_TYPED`、`_STRIDE`、`_COUNTER`（由上面的字节位置除以 8 得来）。

## 编译入口的布局参数

`panvk_d3d12_internal_shader_compile` 的 `binding_layouts` 取上面四套的句柄：

- 结构 `struct panvk_d3d12_binding_layouts` 在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_shader.h`）里，成员是 `VkDescriptorSetLayout set_layouts[PANVK_D3D12_BINDING_LAYOUT_COUNT]`，`PANVK_D3D12_BINDING_LAYOUT_COUNT` 为 4。
- 四个句柄都必须是建好的：为空的结构不合法，缺一套的结构也不合法，都在进编译器之前返回 `VK_ERROR_INITIALIZATION_FAILED`。
- 编译按这四套算描述符集的信息。其余参数与返回见[编译接入的接口](../compile-hook/reference.md)。

## 重映射回调与推常量设置

四个重映射回调在 `src/panfrost/d3d12/d3d12_shader_dxil.c`，每次翻译时装进转换器：

| 回调 | 接受时填的成员 | 拒绝时 |
|---|---|---|
| SRV | `dxil_spv_srv_vulkan_binding.buffer_binding`；描述符表里的再填 `offset_binding` | 写原因，返回假 |
| UAV | `dxil_spv_uav_vulkan_binding.buffer_binding`；描述符表里的再填 `offset_binding`，带计数器时填 `counter_binding` | 同上 |
| CBV | 整份 `dxil_spv_cbv_vulkan_binding`（推常量、缓冲设备地址或堆里的 UBO） | 同上 |
| 采样器 | 没有绑定：一律拒绝（归图形着色器） | 同上 |

`offset_binding` 与 `counter_binding` 的取值（描述符表里的资源与堆里的动态资源）：

| 项 | `offset_binding` | `counter_binding` |
|---|---|---|
| `set`、`binding` | 2、0（与四套布局的第 2 套一致） | 2、0 |
| `bindless.use_heap` | `FALSE`（偏移数组是普通 SSBO，不在堆里） | `TRUE` |
| `root_constant_index`、`bindless.heap_root_offset` | 0、0（翻译库不读，按资源自己的堆下标取元素） | 与同一项 `buffer_binding` 相同 |
| `descriptor_type` | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_SSBO` | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_IDENTITY`（翻译库据此读 64 位地址） |

`offset_binding.bindless.use_heap` 为真时，翻译步长不是 4 的倍数的结构化缓冲报 `SSBO offset buffer must be a bindless buffer.`，见 [design.md](design.md) 的"翻译库在堆模式下怎样读辅助数组"。

带计数器的根描述符拒绝：原因写类别、种类、空间、寄存器与根参数序号。

`ResourceDescriptorHeap` 与 `SamplerDescriptorHeap` 的项（三项都是 `UINT32_MAX`）由回调交给映射函数，映射结果如下：

| 类别 | `buffer_binding` 或采样器绑定 | 辅助绑定 |
|---|---|---|
| CBV、SRV、UAV | 第 0 套 0 号、`use_heap` 为真、`root_constant_index` 为 `UINT32_MAX`、`heap_root_offset` 为 0 | SRV 与 UAV 另填 `offset_binding`（第 2 套 0 号） |
| UAV 带计数器 | 同上 | 另填 `counter_binding`（第 2 套 0 号、`IDENTITY`） |
| 采样器 | 第 1 套 0 号、`use_heap` 为真、`root_constant_index` 为 `UINT32_MAX`、`heap_root_offset` 为 0 | — |
| 纹理（SRV、UAV） | 第 0 套 0 号、`descriptor_type` 为 `IDENTITY` | — |

缺标志的原因串是 `resource class=<类别> kind=<编号> (<种类名>) register_space=0xffffffff register=0xffffffff range=0xffffffff comes from <ResourceDescriptorHeap|SamplerDescriptorHeap>, the root signature Flags=0x<8 位> lack <CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED|SAMPLER_HEAP_DIRECTLY_INDEXED>`。输出清零，其余拒绝情形相同。

拒绝的原因写出类别、种类（编号与名字）、空间、寄存器等字段；它成为这次翻译的第一条错误，日志另有一行 `d3d12_shader_dxil_translate: remap failed: <原因>`，同一类别、种类、空间与寄存器只写第一次。

推常量按三段交给翻译库的两个设置入口，没给根签名时都不调用：

| 设置 | 取值 |
|---|---|
| `dxil_spv_converter_set_root_descriptor_count` | 根描述符的个数 |
| `dxil_spv_converter_set_root_constant_word_count` | 推常量字数减 2 乘根描述符个数（根常量加表偏移的字数） |

## 日志行

每一行都以 `panvk_d3d12:` 开头。同一原因仅写第一次，之后只计数；布局的拒绝与失败按套号分别计数。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panvk_d3d12: binding layouts create rejected: device is <NULL 或 valid>, out_layouts is <NULL 或 valid>; the call needs non-null objects` | 建布局的参数不合法 | 只写第一次 |
| `panvk_d3d12: binding layout set <套号> rejected: descriptor type 0x<十六进制>, descriptor count <个数>; support reports supported <0 或 1>, max variable count <个数>` | `GetDescriptorSetLayoutSupport` 不接受这一套，或变长上限小于请求的个数 | 每个套号只写第一次 |
| `panvk_d3d12: binding layout set <套号> create failed: descriptor type 0x<十六进制>, descriptor count <个数>, VkResult <值>` | `CreateDescriptorSetLayout` 失败 | 每个套号只写第一次 |

## 术语

本节术语见 [README.md](README.md) 的术语表。
