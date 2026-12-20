# 顶点输入的接口

上级：[顶点输入](README.md)。步骤与理由见 [design.md](design.md)。

三个设备核心表项的声明与实现在 mesa 的 `src/panfrost/d3d12/d3d12_element_layout.h` 与 `d3d12_element_layout.c`。元素表翻成 Vulkan 顶点输入的入口在 `d3d12_vertex_input_vk.h` 与 `d3d12_vertex_input_vk.c`，编进 PanVK 一侧的静态库。按区填表在 `d3d12_pipeline_area.c`，输入布局的三项排在三种状态对象之后。

## 对照 DDI

参数结构是 `D3D12DDIARG_CREATEELEMENTLAYOUT_0010`：`pVertexElements`、`NumElements`、`LibraryReference` [SDK: um/d3d12umddi.h:3198-3203]。库引用是 `D3D12DDI_LIBRARY_REFERENCE_0010`：`hLibrary` 与 `PipelineIndex` [SDK: um/d3d12umddi.h:3192-3196]。更早的 `D3D12DDIARG_CREATEELEMENTLAYOUT` 没有库引用 [SDK: um/d3d12umddi.h:2892-2896]；设备核心表 0109 用的是带库引用的 0010 [SDK: um/d3d12umddi.h:13457-13459]。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivateElementLayoutSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATEELEMENTLAYOUT_0010*)` [SDK: um/d3d12umddi.h:3205-3206] | `d3d12_element_layout_calc_private_size` |
| `pfnCreateElementLayout` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATEELEMENTLAYOUT_0010*, D3D12DDI_HELEMENTLAYOUT)` [SDK: um/d3d12umddi.h:3208-3209] | `d3d12_element_layout_create` |
| `pfnDestroyElementLayout` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HELEMENTLAYOUT)` [SDK: um/d3d12umddi.h:2960-2961] | `d3d12_element_layout_destroy` |

元素是 `D3D12DDIARG_INPUT_ELEMENT_DESC` [SDK: um/d3d12umddi.h:2882-2890]：

| 字段 | 类型 | 含义 |
|---|---|---|
| `InputSlot` | `UINT` | 顶点缓冲的输入槽号，0 到 31 |
| `AlignedByteOffset` | `UINT` | 元素在顶点缓冲里的字节偏移；`0xffffffff` 表示追加 |
| `Format` | `DXGI_FORMAT` | 元素的格式 |
| `InputSlotClass` | `D3D12DDI_INPUT_CLASSIFICATION` | 按顶点 0 或按实例 1 [SDK: um/d3d12umddi.h:2876-2881] |
| `InstanceDataStepRate` | `UINT` | 按实例时每多少个实例前进一次 |
| `InputRegister` | `UINT` | 顶点着色器的输入寄存器号，0 到 31 |

API 一侧的元素结构 `D3D12_INPUT_ELEMENT_DESC` 用语义名与语义索引标识输入 [SDK: um/d3d12.h:1453-1462]，分类取值相同 [SDK: um/d3d12.h:1446-1452]。运行时在调用驱动之前把语义名与语义索引解析成输入寄存器号，DDI 的元素因此没有名字。这两个结构不能直接互换：DDI 的元素少 `SemanticName` 与 `SemanticIndex` 两项，多 `InputRegister` 一项。

D3D12 的上限：输入槽 32 个，元素 32 个 [SDK: um/d3d12.h:1037]、[SDK: um/d3d12.h:1041]；顶点着色器输入寄存器 32 个 [SDK: um/d3d12.h:1375]。

拒绝经核心层回调 `pfnSetErrorCb(D3D10DDI_HRTDEVICE, HRESULT)` 交给运行时。建输入布局没有返回值，这是唯一的报错路径。

## 对象与纯函数

```c
SIZE_T
d3d12_element_layout_private_size(
   const D3D12DDIARG_CREATEELEMENTLAYOUT_0010 *pArgs);

SIZE_T APIENTRY
d3d12_element_layout_calc_private_size(
   D3D12DDI_HDEVICE hDevice,
   const D3D12DDIARG_CREATEELEMENTLAYOUT_0010 *pArgs);

VOID APIENTRY
d3d12_element_layout_create(
   D3D12DDI_HDEVICE hDevice,
   const D3D12DDIARG_CREATEELEMENTLAYOUT_0010 *pArgs,
   D3D12DDI_HELEMENTLAYOUT hLayout);

VOID APIENTRY
d3d12_element_layout_destroy(D3D12DDI_HDEVICE hDevice,
                             D3D12DDI_HELEMENTLAYOUT hLayout);

bool
d3d12_element_layout_get_info(const struct d3d12_element_layout *layout,
                              struct d3d12_element_layout_info *out);

const char *
d3d12_element_layout_validate(const D3D12DDIARG_INPUT_ELEMENT_DESC *elements,
                              unsigned count, char *reason,
                              size_t reason_size);

unsigned
d3d12_element_layout_vertex_key_inputs(
   const D3D12DDIARG_SIGNATURE_ENTRY_0012 *signature, unsigned count,
   struct d3d12_gfx_shader_io *table, unsigned table_size);

const char *
d3d12_vertex_input_translate(
   const D3D12DDIARG_INPUT_ELEMENT_DESC *elements, unsigned element_count,
   const D3D12DDIARG_SIGNATURE_ENTRY_0012 *signature, unsigned signature_count,
   const struct d3d12_gfx_shader_key *vertex_key, uint32_t vertex_buffer_ok,
   const struct d3d12_vertex_input_caps *caps,
   struct d3d12_vk_vertex_input *out);
```

`struct d3d12_vertex_input_caps` 定义在 `d3d12_gfx_caps.h`，是 `struct d3d12_gfx_caps` 的 `vertex_input` 一项。

`d3d12_element_layout_private_size` 回答私有内存的字节数：对象头加 `NumElements` 个元素。`d3d12_element_layout_get_info` 交出对象里的元素表副本：

| 字段 | 含义 |
|---|---|
| `count` | 元素数 |
| `elements` | 对象里元素表副本的指针；元素数为 0 时为空 |

`d3d12_element_layout_validate` 接受时返回 NULL，拒绝时把原因写进 `reason` 并返回原因键。`elements` 为空而 `count` 为 0 时接受。`d3d12_element_layout_vertex_key_inputs` 返回写入的项数，签名条目数为 0 或表容量为 0 时返回 0；语义名留空，插值方式写线性。

`d3d12_vertex_input_translate` 的参数 `vertex_buffer_ok` 是调用方计算出的顶点缓冲格式能力掩码，第 i 位为元素 i 的 `d3d12_format_vertex_buffer_supported` 回答；只对被读取的元素起作用，位为 0 的被读取元素按实现不支持拒绝，未被读取的元素不看掩码。

翻译的结果结构：

| 字段 | 含义 |
|---|---|
| `binding_count`、`bindings[32]` | 绑定描述：槽位号、步进字节数、inputRate；零绑定也是一条（步长 0、按顶点） |
| `attribute_count`、`attributes[32]` | 属性描述：位置号、绑定号、Vulkan 格式、偏移；缺元素的用户输入的属性也在其中，绑定号是零绑定 |
| `attribute_zero_formats[32]` | 每个属性的取零格式，与 `attributes` 同下标：取数 pipe 格式纯无符号整数取 `VK_FORMAT_R32G32B32A32_UINT`、纯有符号整数取 `_SINT`、其余取 `_SFLOAT`；零绑定上的属性取它自己的格式 |
| `divisor_count`、`divisors[32]` | divisor 条目：绑定号与步进率 |
| `zero_binding` | 缺元素的用户输入挂接的零绑定槽号；没有缺元素的输入，或找不到空槽与可用位置号时为 `D3D12_VERTEX_INPUT_NO_ZERO_BINDING`（`0xffffffff`）。绘制段对这一绑定一律绑空缓冲 |
| `zero_filled_inputs` | 签名里有而元素表里没有的用户语义输入条数 |
| `unsupported` | 真表示拒绝出自实现的能力，调用方返回 `E_NOTIMPL`；假表示元素表或参数不合法，返回 `E_INVALIDARG` |
| `reason` | 成功时为空串，失败时是原因串 |

能力结构：

| 字段 | 含义 |
|---|---|
| `max_bindings` | `maxVertexInputBindings` |
| `max_attributes` | `maxVertexInputAttributes`，也是属性位置号的上限 |
| `max_binding_stride` | `maxVertexInputBindingStride` |
| `max_divisor` | `maxVertexAttribDivisor`；0 表示实现不报按实例步进率，按实例的步进率只能是 1 |
| `zero_divisor` | `vertexAttributeInstanceRateZeroDivisor` |

## 元素与 Vulkan 结构

| 元素字段 | 写入的 Vulkan 字段 | 说明 |
|---|---|---|
| `InputSlot` | `VkVertexInputBindingDescription.binding` 与 `VkVertexInputAttributeDescription.binding` | 绑定号就是槽位号 |
| 该槽位全部元素的偏移与字节数 | `VkVertexInputBindingDescription.stride` | 取槽内范围的最大终点 |
| `InputSlotClass` | `VkVertexInputBindingDescription.inputRate` | 按顶点取 `VK_VERTEX_INPUT_RATE_VERTEX`（0），按实例取 `VK_VERTEX_INPUT_RATE_INSTANCE`（1）[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2472-2476] |
| `InstanceDataStepRate` | `VkVertexInputBindingDivisorDescription.divisor` | 按实例且步进率不等于 1 时写一条 |
| `Format` | `VkVertexInputAttributeDescription.format` | 经 `d3d12_format_vertex_pipe` 换成顶点取数的 pipe 格式，再经 `d3d12_panvk_vk_format` 换成 `VkFormat`；元素字节数另经 `d3d12_format_element_bytes` 按 DXGI 格式回答（`B8G8R8X8_UNORM` 是 4 字节、取数格式是 `B8G8R8_UNORM`） |
| `AlignedByteOffset` | `VkVertexInputAttributeDescription.offset` | 追加时按前一元素的终点计算 |
| `InputRegister` | `VkVertexInputAttributeDescription.location` | 经顶点变体键输入表取位置号；表里没有时取寄存器号 |

三个 Vulkan 结构的字段 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:4098-4102]、[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:4104-4109]、[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8588-8591]：

| 结构 | 字段 |
|---|---|
| `VkVertexInputBindingDescription` | `binding`、`stride`、`inputRate` |
| `VkVertexInputAttributeDescription` | `location`、`binding`、`format`、`offset` |
| `VkVertexInputBindingDivisorDescription` | `binding`、`divisor` |

本模块只交出这三组普通数组，不建 Vulkan 管线对象。把它们填进 `VkPipelineVertexInputStateCreateInfo` 与 `VkPipelineVertexInputDivisorStateCreateInfo`、再交给 Vulkan 管线创建的步骤归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)。divisor 的能力来自 `VkPhysicalDeviceVertexAttributeDivisorProperties.maxVertexAttribDivisor` [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8581-8586] 与 `VkPhysicalDeviceVertexAttributeDivisorFeatures.vertexAttributeInstanceRateZeroDivisor` [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8600-8605]；绑定数、属性数与步进字节数来自 `VkPhysicalDeviceLimits` 的三项 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:3495-3498]。

PanVK 报出的取值：绑定数与属性数在 v9 起都是 32（`MAX_VBS` 与 `MAX_VS_ATTRIBS`，v9 以前 16），步进字节数 65535（`MESA_VK_MAX_VERTEX_BINDING_STRIDE`），`maxVertexAttribDivisor` 是 4294967295，零 divisor 能力为真（[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:883-889]、[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:1186-1191]、[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:565-566]）。

## 顶点取数格式的允许表

`d3d12_format_vertex_pipe` 回答的 47 个允许取值与取数格式。允许表的出处是微软格式支持表的 `Input Assembler Vertex Buffer` 一行（必需 44 个、可选 3 个）[网页: https://learn.microsoft.com/windows/win32/direct3ddxgi/format-support-for-direct3d-11-0-feature-level-hardware]；取数格式经 `d3d12_panvk_vk_format` 换成 `VkFormat` 交给后端。表外的取值（含 `DXGI_FORMAT_UNKNOWN`、`DXGI_FORMAT_FORCE_UINT`（`0xffffffff`）与 sRGB 视图）回答 `PIPE_FORMAT_NONE`，顶点缓冲能力为不支持。

| DXGI 取值 | 格式 | 要求 | 元素字节 | 取数的 pipe 格式 |
|---|---|---|---|---|
| 2、3、4 | `R32G32B32A32_FLOAT`、`_UINT`、`_SINT` | 必需 | 16 | 同名 |
| 6、7、8 | `R32G32B32_FLOAT`、`_UINT`、`_SINT` | 必需 | 12 | 同名 |
| 10～14 | `R16G16B16A16_FLOAT`、`_UNORM`、`_UINT`、`_SNORM`、`_SINT` | 必需 | 8 | 同名 |
| 16、17、18 | `R32G32_FLOAT`、`_UINT`、`_SINT` | 必需 | 8 | 同名 |
| 24、25、26 | `R10G10B10A2_UNORM`、`_UINT`、`R11G11B10_FLOAT` | 必需 | 4 | 同名 |
| 28、30、31、32 | `R8G8B8A8_UNORM`、`_UINT`、`_SNORM`、`_SINT` | 必需 | 4 | 同名 |
| 34～38 | `R16G16_FLOAT`、`_UNORM`、`_UINT`、`_SNORM`、`_SINT` | 必需 | 4 | 同名 |
| 41、42、43 | `R32_FLOAT`、`_UINT`、`_SINT` | 必需 | 4 | 同名 |
| 49～52 | `R8G8_UNORM`、`_UINT`、`_SNORM`、`_SINT` | 必需 | 2 | 同名 |
| 54、56～59 | `R16_FLOAT`、`R16_UNORM`、`_UINT`、`_SNORM`、`_SINT` | 必需 | 2 | 同名 |
| 61～64 | `R8_UNORM`、`_UINT`、`_SNORM`、`_SINT` | 必需 | 1 | 同名 |
| 85、86 | `B5G6R5_UNORM`、`B5G5R5A1_UNORM` | 可选 | 2 | 同名 |
| 87 | `B8G8R8A8_UNORM` | 必需 | 4 | 同名 |
| 88 | `B8G8R8X8_UNORM` | 必需 | 4 | `B8G8R8_UNORM`（第四分量按缺失分量取 1，理由见 [design.md](design.md) 的"顶点取数格式与格式判定"） |
| 115 | `B4G4R4A4_UNORM` | 可选 | 2 | 同名 |

"同名"指 `PIPE_FORMAT_<名>` 与 `DXGI_FORMAT_<名>` 同名的 pipe 格式。能力回答的规则：取数格式为 `PIPE_FORMAT_NONE` 的格式不报 `VERTEX_BUFFER` 位；其余取值按取数 pipe 格式的缓冲特性回答（`d3d12_format_vertex_buffer_supported`），建管线时被读取元素的判定用同一个函数。在 Mali Valhall（`PAN_ARCH >= 9`）上，可选格式 `B5G6R5_UNORM`（85）与 `B5G5R5A1_UNORM`（86）含 `VERTEX_BUFFER` 缓冲特性；可选格式 `B4G4R4A4_UNORM`（115）对应的硬件 `RGBA4_UNORM` 无顶点属性取数能力（`src/panfrost/lib/pan_format.c` 不含 `PAN_BIND_VERTEX_BUFFER`），后端缓冲特性不含 `VERTEX_BUFFER`，因此能力查询回答无 `D3D12DDI_FORMAT_SUPPORT_VERTEX_BUFFER`，共 46 个格式报告该位。

## `D3D12_APPEND_ALIGNED_ELEMENT` 与 `InputRegister`

`D3D12_APPEND_ALIGNED_ELEMENT` 的值是 `0xffffffff` [SDK: um/d3d12.h:592]。它不是一个字节偏移，表示元素紧接同一槽位的前一元素，按元素字节数与 4 中较小者向上取整。元素表的第一项以偏移 0 为基准。元素的字节数由格式决定，块压缩格式按一个压缩块计。

`InputRegister` 是顶点着色器的输入寄存器号，0 到 31。API 一侧的语义名与语义索引由运行时解析成这个号，驱动的元素与签名都按寄存器号对位。签名条目带寄存器号、分量掩码、分量类型与最小精度，不带语义名；元素用 `InputRegister` 找签名条目，位置号再由顶点变体键的输入表给出。一个寄存器对应一个位置号，因此两个元素指向同一寄存器时按同一位置号拒绝。

## 返回码与原因串

翻译入口返回原因串，`unsupported` 决定调用方返回哪个码。

| 条件 | 原因串的内容 | `unsupported` |
|---|---|---|
| 结果结构为空 | 字面量 `"output=NULL"`，不写日志 | — |
| 能力指针为空 | `caps=NULL`，没有给出实现的能力 | 假 |
| 元素表为空而元素数非 0 | 元素表为 NULL 与元素数 | 假 |
| 输入签名为空而条目数非 0 | 签名为 NULL 与条目数 | 假 |
| 输入签名条目数超过 32 | 条目数与上限 | 假 |
| 元素表不合法 | 合法性规则的原因键与原因串 | 假 |
| 被读取的元素数超过实现报出的属性数 | 被读取的元素数与 `maxVertexInputAttributes` | 真 |
| 元素的格式没有元素字节数（表外取值、名字含 `TYPELESS`、块压缩），被读取与未被读取的元素同样判 | 元素序号与 DXGI 格式，句中有 "no element byte count"（原因键 `element format size`） | 假 |
| 被读取元素的格式能力位为 0（取数格式在允许表以外，或后端对取数格式不报顶点缓冲特性） | 元素序号、DXGI 格式与取数 pipe 格式，句中有 "not reported with D3D12DDI_FORMAT_SUPPORT_VERTEX_BUFFER"（原因键 `element format`） | 真 |
| 被读取元素的取数格式没有 Vulkan 对应项 | 元素序号、DXGI 格式、pipe 格式与字节数（原因键 `element format`） | 真 |
| 位置号不小于属性数（或 64） | 元素序号与位置号 | 真 |
| 两个元素的位置号相同 | 元素序号、`InputRegister` 与位置号 | 假 |
| 按实例的步进率为 0 而实现不报零 divisor | 元素序号与槽位号 | 真 |
| 按实例的步进率超过 `maxVertexAttribDivisor` | 元素序号、步进率与上限 | 真 |
| 槽位号不小于 `maxVertexInputBindings` | 槽位号与上限 | 真 |
| 绑定数超过数组容量 | 槽位号与容量 | 真 |
| 步进字节数超过 `maxVertexInputBindingStride` | 槽位号、步进字节数与上限 | 真 |

未被读取的元素（寄存器号不小于 32、签名里没有用户条目或该寄存器只有系统值条目）不拒绝：写一次原因（原因键 `element not consumed`，串含元素序号、`InputRegister` 与签名条目数，句中有 "the element is ignored"），元素不产生属性，也不让它的槽位产生绑定。缺元素的用户输入挂不上零绑定（找不到空槽、位置号越过能力、与已有位置号重复或属性表装不下）同样不拒绝：写一次原因（原因键 `zero binding`，串含寄存器、位置号与元素数、签名条目数），该输入不产生属性。

建立入口与大小入口的返回码见 [design.md](design.md) 的"建立入口与合法性规则"：没法复制的参数返回 `E_INVALIDARG`；元素的取值与库引用不在建立时判。

## 日志行

建立入口每次成功写一行概要，再为每个元素写一行：

```
pfnCreateElementLayout: element layout <地址> created: elements=<数>, slots=0x<8 位十六进制>
pfnCreateElementLayout: element layout <地址>: element[<序号>]: InputSlot=<值>, AlignedByteOffset=<值>, Format=<值>, InputSlotClass=<值>, InstanceDataStepRate=<值>, InputRegister=<值>
```

第一行写出元素数与槽位掩码；第二行每个元素一行，字段次序与 `D3D12DDIARG_INPUT_ELEMENT_DESC` 相同。

拒绝行与销毁行：

```
pfnCreateElementLayout: element layout <地址> rejected: <原因>, E_INVALIDARG (0x80070057) reported to the runtime
pfnCreateElementLayout: invalid argument: hDevice is NULL, the element layout <地址> is not created and no error is reported to the runtime
pfnCreateElementLayout: invalid argument: pDrvPrivate is NULL, E_INVALIDARG (0x80070057) reported to the runtime
pfnDestroyElementLayout: invalid argument: the element layout handle is NULL, nothing is released
pfnDestroyElementLayout: element layout <地址> has no created marker (magic=0x<值>, expected 0x59414c45), the creation did not succeed and nothing is released
```

原因键：`null arguments`、`element count`、`null element table`、`input slot`、`input slot class`、`per-vertex step rate`、`input slot rate`、`element offset`、`pipeline library`、`null device`、`null private memory`、`size reply`、`not created`、`null handle`、`no set error callback`。同一原因只在第一次写出全文，之后只计数；计数由 `CloseAdapter` 的汇总行写出。

翻译的拒绝行、未被读取的行与读 0 的行：

```
d3d12_vertex_input_translate: the vertex input is rejected: <原因>
d3d12_vertex_input_translate: elements[<序号>].InputRegister=<号> has no user entry (SystemValue 0) in the vertex shader input signature (<签名条目数> entries); the element is ignored
d3d12_vertex_input_translate: vertex shader input register <号> (mask 0x<值>, no semantic name in the DDI signature) has no element in the input layout (<元素数> elements, <签名条目数> signature entries); it reads 0 by the D3D rule on the zero binding slot <槽号>
```

读 0 的行挂不上零绑定时句末没有 "on the zero binding slot" 一段。缺元素的用户输入挂不上零绑定时另写一行，原因键 `zero binding`，串里写出寄存器、位置号、上限或已有位置号与元素数、签名条目数，句末写 "the input reads 0 without an attribute"。

翻译的原因键：`null caps`、`null element table`、`null signature`、`signature count`、合法性规则的七个键、`attribute count`、`element format size`、`element format`、`attribute location`、`duplicate location`、`instance step rate zero`、`instance step rate`、`binding index`、`binding count`、`binding stride`、`element not consumed`、`zero binding`、`input without element`。

设备没有 `pfnSetErrorCb` 时，建立入口的错误只写日志：

```
pfnCreateElementLayout: device <设备> has no pfnSetErrorCb, the error 0x<码> is only written to the log
```

## 计数

建成的输入布局把设备的存活输入布局数加一，销毁入口减一。计数按 `D3D12_DEVICE_LIVE_ELEMENT_LAYOUT` 存进设备对象的九类未释放计数，经 `d3d12_device_live_objects` 交出为 `element_layouts` 一项。销毁设备的未释放行只写前五项（分配、上下文、同步、着色器与管线状态），输入布局不在这五项里。
