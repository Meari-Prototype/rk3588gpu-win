# 顶点输入的设计

上级：[顶点输入](README.md)。函数、对照表与日志行见 [reference.md](reference.md)。

本模块有两部分。输入布局对象由 `d3d12_element_layout.c` 的三个设备核心表项管：`pfnCalcPrivateElementLayoutSize` 回答私有内存的字节数，`pfnCreateElementLayout` 复制元素表并建对象，`pfnDestroyElementLayout` 拆对象。元素表翻成 Vulkan 顶点输入由 `d3d12_vertex_input_vk.c` 的纯函数 `d3d12_vertex_input_translate` 给出：不分配内存、不建后端对象、不依赖设备。图形管线状态在组装时调用它，结果交给 Vulkan 管线创建。

## 对象与私有内存

运行时按大小函数的返回值分配私有内存，随后建立入口在这块内存里就地构造对象。两处用同一个函数 `d3d12_element_layout_private_size` 算大小。

| 部分 | 大小 |
|---|---|
| 对象头 | `sizeof(struct d3d12_element_layout)`：建成标记、元素数与设备对象指针 |
| 元素表副本 | `NumElements` 乘 `sizeof(D3D12DDIARG_INPUT_ELEMENT_DESC)`，紧接对象头 |

在 x64 与 ARM64 上对象头 16 字节、元素 24 字节。元素表的副本不引用运行时的数组：运行时在建立入口返回之后可以释放或改写它，图形管线状态取副本时元素表可能已经释放。对象头里的设备对象指针用于销毁时找到存活计数，元素数决定副本的长度。

建立入口只在通过空指针与容量检查之后才写这块内存。拒绝的调用一个字节也不写；运行时若在失败的创建路径上仍调用销毁入口，对象头里的建成标记不是常量 `0x59414C45`（四个字符 `ELAY` 按小端读成），销毁只写一行原因，不改计数。

## 建立入口与合法性规则

建立入口只复制元素表与库引用，不判元素的取值，也不判库引用。原因：开发板实测运行时对经 `pfnSetErrorCb` 报告的错误移除设备，建输入布局时的拒绝会使设备被移除；元素的取值在建图形管线状态时由顶点输入翻译判，库引用由图形管线状态判（非空时回 `E_NOTIMPL`）。建立入口只拒绝没法复制的调用，经 `pfnSetErrorCb` 报 `E_INVALIDARG`：

| 条件 | 原因串写的字段与取值 |
|---|---|
| 参数为空 | `pArgs is NULL` |
| 元素数超过 32（私有内存按上限内的元素数给出，装不下） | `NumElements=<数> exceeds 32 (D3D12_VS_INPUT_REGISTER_COUNT), ...` |
| 元素表为空而元素数非 0 | `NumElements=<数> but pVertexElements is NULL` |

大小入口只回字节数（参数为空或元素数超过 32 时回 0），不判元素的取值。

`d3d12_element_layout_validate` 是唯一的合法性规则，只由顶点输入翻译在建图形管线状态时调用。接受时返回 NULL；拒绝时把对象、字段与取值写进原因串并返回这一类拒绝的原因键，图形管线状态回 `E_INVALIDARG`：

| 条件 | 原因串写的字段与取值 |
|---|---|
| 元素数超过 32 | `NumElements=<数> exceeds 32 (D3D12_VS_INPUT_REGISTER_COUNT)` |
| 元素表为空而元素数非 0 | `NumElements=<数> but pVertexElements is NULL` |
| 槽位不小于 32 | `elements[<序号>].InputSlot=<值> is not below 32 (D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT)` |
| 分类不是按顶点 0 或按实例 1 | `elements[<序号>].InputSlotClass=<值> is not PER_VERTEX_DATA (0) or PER_INSTANCE_DATA (1)` |
| 按顶点而步进率非 0 | `elements[<序号>].InstanceDataStepRate=<值> must be 0 for PER_VERTEX_DATA` |
| 同一槽位的分类或步进率不一致 | 两项的序号、分类、步进率与槽位号 |
| 显式偏移加元素字节数越过 32 位 | `elements[<序号>].AlignedByteOffset=<值> plus <字节数> bytes of the format wraps the 32-bit offset` |
| 追加偏移加元素字节数越过 32 位 | 前一元素的终点、元素字节数与追加规则的原文 |

- 元素表为空且元素数为 0 时接受：对象可以是空布局。图形管线状态的 `hElementLayout` 为空时不经本对象，翻译同样接受空的元素表。
- 槽位上限 32 取自 D3D12 的 `D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT`；元素数上限 32 取自 `D3D12_VS_INPUT_REGISTER_COUNT`，一个元素对应一个顶点着色器输入寄存器。
- 分类与步进率是槽位的属性：同一个槽位的各元素必须同为按顶点或同为按实例，步进率也必须相同。翻译时按槽位的第一项取 inputRate 与 divisor。

## 元素到签名与位置号

元素没有语义名，只有输入寄存器号。翻译按 `InputRegister` 在顶点着色器的输入签名里找同一寄存器的用户条目（`SystemValue` 为 0 的项），据此把元素分成被读取与未被读取两类：

| 情形 | 处理 |
|---|---|
| 签名里有这一寄存器的用户条目 | 被读取：产生属性，位置号取顶点变体键输入表里同一寄存器的位置号，表里没有时取寄存器号 |
| 签名里没有这一寄存器，或该寄存器只有系统值条目，或寄存器号不小于 32 | 未被读取：忽略（见下一节） |
| 同一位置号已有别的被读取元素 | 拒绝，`E_INVALIDARG`。Vulkan 的属性按位置号编号，两项同号无法分别绑定 |

顶点变体键的输入表由 `d3d12_element_layout_vertex_key_inputs` 按输入签名填：一项签名条目一项，用户语义的位置号取寄存器号、分量号取掩码里最低的置位（x 为 0），系统值的位置号与分量号记 0。语义名留空，DDI 的签名不带名字；掩码、分量类型与最小精度按原样复制，插值方式记线性。阶段链接与插值计算顶点键时把输入表留空，本模块按输入签名填它，翻译库因此能按表里的寄存器、掩码、位置号与分量对上顶点输入。表只取决于输入签名，与元素表无关；属性描述的位置号再按同一张表取，两处取到同一对号。

位置号取寄存器号与[阶段链接与插值](../linkage/design.md)的规则相同：D3D 按寄存器与分量连接两个阶段，寄存器号就是位置号的最小可用编号，也与翻译库的缺省位置号一致。Vulkan 的属性描述只有位置号字段，分量号不写进属性描述，只留在键里供翻译库按位置号与分量对上签名。

## 未被读取的元素

未被读取的元素不产生属性，也不让它的槽位产生绑定。D3D 的规则允许布局里有着色器不用的元素，应用与级别之间的布局常按最大的顶点格式共用一份：D3D11On12 在交给 D3D12 之前跳过按寄存器找不到的元素，vkd3d-proton 的属性翻译对找不到签名条目的元素同样跳过 [参考: ext-src\D3D11On12\include\InputLayout.inl:40-55]、[参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:5931-6027]。按 `E_INVALIDARG` 拒绝会使运行时移除设备，与两份参考的做法不同。

未被读取的元素仍参加其余步骤：

- 偏移照算：同一槽位后面的元素以它的终点为追加基准，步进字节数取槽内全部元素（含未被读取的）的最大终点（vkd3d-proton 对全部元素算偏移）。
- 合法性规则照判：`d3d12_element_layout_validate` 不区分元素是否被读取。
- 格式仅要求有元素字节数：字节数为 0 时仍按参数错误拒绝（追加偏移与步进字节数都算不出来）；取数格式不在允许表里不构成拒绝。
- 每种原因写一次原因行（原因键 `element not consumed`，串里有元素序号、`InputRegister`、签名条目数与 "the element is ignored"），之后只计数。

开发板实测 D3D12 运行时在调用 `pfnCreateElementLayout` 之前，已按顶点着色器的输入签名剔除未被读取的元素，先完成追加偏移计算并保留后续被读取元素的显式字节偏移（探针声明偏移 0、追加偏移 8 的未读取元素与追加偏移 24 的三个元素时，运行时向驱动传入 `elements=2`，两项偏移分别为 0 与 24，`element not consumed` 日志为 0 行）。当上层转换层或单测未做裁剪而直接向驱动传入未被读取的元素时，翻译入口按本节规则忽略。

## 偏移计算

元素的偏移按下面的次序取：

1. `AlignedByteOffset` 不是 `D3D12_APPEND_ALIGNED_ELEMENT`（`0xffffffff`）时，原样作为偏移。
2. 取追加值时，基准是同一槽位前一元素的终点，元素表的第一个元素以 0 为基准。
3. 追加的偏移按元素的字节数与 4 中较小者向上取整：`offset = align(base, min(4, bytes))`。元素字节数由 `d3d12_format_element_bytes` 给出。
4. 偏移加元素字节数越过 32 位时拒绝。

第 2、3 条与 vkd3d-proton 的 `compute_input_layout_offsets` 相同 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:4219-4258]。显式偏移可以回退：第二个元素的偏移小于第一个元素的终点时，追加的基准仍是前一元素的终点，不是槽内范围的最大终点。两个值分开记，前者用于追加，后者用于步进字节数。

元素字节数为 0 的格式（表外取值、名字含 `TYPELESS`、块压缩）在合法性规则里不判偏移，在翻译时按参数错误拒绝（原因键 `element format size`）：被读取与未被读取的元素同样处理，追加偏移与步进字节数都算不出来。`B8G8R8X8_UNORM` 的元素字节数按 DXGI 格式回答，是 4。

## 顶点取数格式与格式判定

元素的 `Format` 不直接换 VkFormat，先经 `d3d12_format_vertex_pipe`（`d3d12_format.c`）换成顶点取数的 pipe 格式：

- 允许表是微软格式支持表（FL11_0 与 FL12_0 两份一致）的 `Input Assembler Vertex Buffer` 一行：必需的 44 个加可选的 `B5G6R5_UNORM`、`B5G5R5A1_UNORM` 与 `B4G4R4A4_UNORM`，共 47 个取值 [网页: https://learn.microsoft.com/windows/win32/direct3ddxgi/format-support-for-direct3d-11-0-feature-level-hardware]。允许表以外的取值（含 `DXGI_FORMAT_UNKNOWN` 与 sRGB 视图）回答 `PIPE_FORMAT_NONE`。逐个取值的表见 [reference.md](reference.md) 的"顶点取数格式的允许表"。
- `B8G8R8X8_UNORM`（88）回答 `PIPE_FORMAT_B8G8R8_UNORM`：元素是四个字节，X 分量是缺失分量，功能规范 19.1.3.3 规定缺失分量为 0、A 分量为 1；3 字节的 BGR 格式读出同样的前三个字节，Vulkan 对缺失的分量填 1，两者对顶点取数等价；Mali 对 `B8G8R8_UNORM`（`RGB8_UNORM`、`BGR1` 分量映射）报顶点缓冲特性（mesa 的 `src/panfrost/lib/pan_format.c`）。元素字节数与追加偏移仍按 4 字节。这一取法没有参考：vkd3d-proton 与 DXVK 都取 4 分量的 `B8G8R8A8`，第四分量读出内存里的字节，与规范差一个分量。
- 其余取值回答 `d3d12_format_to_pipe` 的视图格式。

顶点缓冲能力的判定与能力回答同源：`d3d12_format_vertex_buffer_supported`（`d3d12_format_support.c`）先取取数格式，为 `NONE` 时回答不支持；否则经后端表的 `format_features` 一项取该取数格式的缓冲特性，含 `D3D12DDI_FORMAT_SUPPORT_VERTEX_BUFFER` 的来源位时回答支持。`pfnCheckFormatSupport` 的 `VERTEX_BUFFER` 位与建管线时被读取元素的判定都调这一个函数，两处的回答因此一致：能力回答不报 IA 位的格式，建管线时被读取也同样拒绝。图形管线状态在建管线时逐元素调它，把第 i 位为元素 i 回答的掩码 `vertex_buffer_ok` 传给翻译入口；位为 0 的被读取元素按实现不支持拒绝（`E_NOTIMPL`，原因键 `element format`）。与参考不同：vkd3d-proton 的能力回答原样报 Vulkan 的位，不看允许表。能力回答改变的格式是允许表以外的全部取值：`A8_UNORM`（65）、`R9G9B9E5_SHAREDEXP`（67）、`R8G8B8A8_UNORM_SRGB`（29）一类不再报 IA 位；sRGB 视图 PanVK 本来就不报顶点缓冲特性，回答不变。取数格式为 `NONE` 的查询不查后端，也不写日志：能力查询对大量格式本来回答 0。

三个可选格式在 Mali Valhall（`PAN_ARCH >= 9`，含开发板的 v10）上的硬件支持不同：`B5G6R5_UNORM`（85）与 `B5G5R5A1_UNORM`（86）具备硬件顶点属性取数，报告 `VERTEX_BUFFER` 位（开发板实测取数与规范位模式一致）；`B4G4R4A4_UNORM`（115）对应的硬件格式 `RGBA4_UNORM`（`src/panfrost/genxml/v10.xml`）仅支持纹理采样与渲染目标，硬件顶点属性取数单元不支持该格式（开发板实测顶点取数返回全 0），Vulkan 规范也不要求四个 16 位 4444 格式具备任何缓冲或顶点缓冲特性 [参考: ext-src\vulkan-docs\chapters\formats.adoc:3399-3411]。mesa 的 `src/panfrost/lib/pan_format.c` 对 `PAN_ARCH >= 9` 的 `R4G4B4A4_UNORM`、`B4G4R4A4_UNORM`、`A4R4G4B4_UNORM`、`A4B4G4R4_UNORM` 仅保留纹理采样与渲染目标标志、不含 `PAN_BIND_VERTEX_BUFFER`，Vulkan 驱动与 D3D12 的 `d3d12_format_vertex_buffer_supported` 由此自然对 `B4G4R4A4_UNORM` 回答无顶点缓冲特性（v10 上共 46 个格式报告 `VERTEX_BUFFER` 位，读取 115 的图形管线以 `E_NOTIMPL` 拒绝并写入原因行）。

## 两个输入槽与步进字节数

绑定描述按用到的槽位号从小到大写，一项对一条绑定：

| Vulkan 字段 | 取值 |
|---|---|
| `binding` | `InputSlot` 原样，因此 Vulkan 的绑定号就是 D3D 的输入槽号 |
| `stride` | 该槽位全部元素的偏移加元素字节数的最大值 |
| `inputRate` | 该槽位全部元素为按实例时取 `VK_VERTEX_INPUT_RATE_INSTANCE`，否则取 `VK_VERTEX_INPUT_RATE_VERTEX` |

属性描述按被读取的元素写：`location` 取位置号，`binding` 取槽位号，`format` 取顶点取数格式换出的 Vulkan 格式，`offset` 取上一节得到的偏移。两组数组的上限都是 32 项，与元素的寄存器数一致；实际可用项数由实现的能力决定（下一节）。绑定描述只由被读取的元素触发：槽位的分类、步进率与各项上限检查都只在被读取的元素第一次用到该槽位时做，未被读取的元素不让它的槽位产生绑定。

`stride` 只描述布局本身：D3D12 的真实步进来自绘制时顶点缓冲视图的 `StrideInBytes`，同一个输入布局可以配不同的步进。绘制归[绘制、拷贝与 Bundle](../../draw/README.md)。

## 按实例的步进率与 divisor

`InstanceDataStepRate` 在按顶点的槽位上必须为 0（合法性规则）。按实例的槽位按下面的规则给出 `VkVertexInputBindingDivisorDescription`：

| 步进率 | 绑定 | divisor 条目 | 条件 |
|---|---|---|---|
| 1 | `VK_VERTEX_INPUT_RATE_INSTANCE` | 不写，Vulkan 的缺省 divisor 是 1 | 无 |
| 0 | `VK_VERTEX_INPUT_RATE_INSTANCE` | 写一条，divisor 0 | 实现须报出零 divisor（`vertexAttributeInstanceRateZeroDivisor`） |
| 大于 1 | `VK_VERTEX_INPUT_RATE_INSTANCE` | 写一条，divisor 等于步进率 | 实现报出的 `maxVertexAttribDivisor` 不小于步进率 |

实现报出的能力由调用方经 `struct d3d12_vertex_input_caps`（`d3d12_gfx_caps.h`）传入。图形管线状态从后端表的 `gfx_caps` 一项取得（[内部设备](../../backend/device-mode/design.md)），取值是内部逻辑设备的物理设备属性：

| 字段 | 含义 | PanVK 的取值（v9 起） |
|---|---|---|
| `max_bindings` | `maxVertexInputBindings` | 32（`MAX_VBS`） |
| `max_attributes` | `maxVertexInputAttributes` | 32（`MAX_VS_ATTRIBS`） |
| `max_binding_stride` | `maxVertexInputBindingStride` | 65535（`MESA_VK_MAX_VERTEX_BINDING_STRIDE`） |
| `max_divisor` | `maxVertexAttribDivisor`；内部设备没有启用 `vertexAttributeInstanceRateDivisor` 时为 0，表示只接受步进率 1 | 4294967295 |
| `zero_divisor` | 启用特性里的 `vertexAttributeInstanceRateZeroDivisor` | 真 |

PanVK 的两个上限按架构取值：v9 起（Valhall）顶点属性与顶点缓冲都按资源表的描述符索引，`MAX_VBS` 与 `MAX_VS_ATTRIBS` 都是 32；v9 以前保持 16。依据是 D3D12 要求 32 个输入槽与 32 个输入寄存器，gallium panfrost 对 arch >= 9 同样报 32 个顶点输入（mesa 的 `src/gallium/drivers/panfrost/pan_screen.c` 的 `max_inputs`）。顶点着色器的驱动描述符表依次放 `MAX_VS_ATTRIBS` 个属性描述符、一个哑采样器、动态缓冲与顶点缓冲（`csf/panvk_vX_cmd_draw.c` 与 `panvk_vX_nir_lower_descriptors.c` 按同一个值排）。

这一上限同时是 Vulkan 驱动报告的 `maxVertexInputBindings` 与 `maxVertexInputAttributes`：v10 的 Vulkan 驱动由 16 变为 32，Vulkan 一致性测试中顶点输入的用例要按新的上限再运行一次。

## 缺元素的输入与零绑定

顶点着色器的输入签名里有用户语义输入、而元素表里没有提供它的寄存器时，按 D3D 规则读出 0。这样的输入挂接到零绑定上：

- 零绑定取 `[0, min(32, max_bindings))` 里没有被读取元素占用的最小槽号；结果的 `zero_binding` 记下槽号，没有缺元素的输入时记 `D3D12_VERTEX_INPUT_NO_ZERO_BINDING`（`0xffffffff`）。
- 每个这样的输入一条属性：位置号取顶点变体键输入表或寄存器号，格式按签名条目的 `RegisterComponentType` 取 4 分量的 32 位格式（`UINT32` 取 `VK_FORMAT_R32G32B32A32_UINT`，`SINT32` 取 `_SINT`，`FLOAT32` 与 `UNKNOWN` 等其余取 `_SFLOAT`），偏移 0。
- 零绑定本身加一条绑定：步长 0、按顶点步进（每个顶点重复同一份零值）。
- 绘制时零绑定一律绑设备级全零顶点缓冲（64 字节全 0、偏移 0、步长 0），与应用在这个槽上绑了什么无关，归[绘制、拷贝与 Bundle](../../draw/README.md)。Vulkan 的 `nullDescriptor` 规则规定从空缓冲取数时数值为 0、G、B、A 缺失的分量填 (0,0,1) [参考: ext-src\vulkan-docs\chapters\fxvertex.adoc:805-814]；但 PanVK 对空缓冲写入的 `NULL_DESCRIPTOR`（`csf/panvk_vX_cmd_draw.c` 与 `src/panfrost/genxml/v10.xml`）在 Mali v10 硬件上不看属性描述符的 4 分量格式，固定返回 `(0, 0, 0, 1)`（开发板实测 `input_unbound` 读回 `0,0,0,1065353216`）。改绑有真实 GPU 地址的全零顶点缓冲后，4 分量 32 位格式从前 16 字节确定读出 `(0, 0, 0, 0)`，与 D3D 的读 0 规则一致。DXVK 把输入布局没有提供的输入同样替换为 0 [参考: ext-src\dxvk\src\dxvk\dxvk_shader_spirv.cpp:76-90]。
- 找不到空槽、位置号越过能力、与已有位置号重复或属性表装不下时不挂：该输入不产生属性，仍按 D3D 规则读 0，写一次原因（原因键 `zero binding`，串里有寄存器、位置号与元素数、签名条目数）。取值在 Vulkan 下未定义，按 PanVK 对没有属性的位置号写空描述符的行为读出 0。
- 结果的 `zero_filled_inputs` 计数照加；每个这样的输入写一行（寄存器、掩码、元素数、签名条目数），挂上零绑定时句末带出零绑定的槽号。

系统值不计入：它们由管线提供，不来自顶点缓冲。签名里没有元素提供的输入与元素未被读取是两种情形：前者挂零绑定，后者忽略元素。开发板实测的运行时内部图形管线没有输入布局、输入签名也是 0 项，这一路径不产生缺元素的输入。

## 取零格式与设备级全零缓冲

每个属性另记一个取零格式（结果的 `attribute_zero_formats[]`，与属性同下标）：被读取元素的顶点取数 pipe 格式是纯无符号整数时取 `VK_FORMAT_R32G32B32A32_UINT`，纯有符号整数时取 `_SINT`，其余取 `_SFLOAT`；零绑定上的属性取零格式就是它自己的格式。用途：属性引用的输入槽没有绑定顶点缓冲时，D3D 规定读出的每个分量都是 0、缺失的分量不按属性格式补缺省值（功能规范 8.20），而 Mali v10 的空缓冲描述符（`NULL_DESCRIPTOR`）忽略属性格式、固定返回 `(0, 0, 0, 1)`，且原元素的 `AlignedByteOffset` 可以任意大。内部设备在建逻辑设备时一并分配一块 64 字节、内容清零的设备级全零顶点缓冲（销毁逻辑设备时释放）；绘制段遇到未绑定槽时按偏移 0、大小 64、步长 0 绑定这块全零缓冲，同时把使用该槽的属性格式换成取零格式、属性偏移改成 0，使取数始终落在全零缓冲的 `[0, 16)` 范围内读出 `(0, 0, 0, 0)`；槽重新绑定后同时恢复管线状态的原格式与原偏移，归[绘制、拷贝与 Bundle](../../draw/README.md)。

## 顶点缓冲越界读取与硬件限制

当输入装配器计算的取数地址超出绑定的顶点缓冲视图范围时，D3D11.3 功能规范 8.19.2 与 19.1.3.3 规定非缺失分量返回 `0`，缺失分量返回缺省值（缺失的 A 取 `1`，缺失的 R、G、B 取 `0`）。

Vulkan 将顶点属性越界读取的行为分为两档：

- Vulkan 1.0 核心特性 `robustBufferAccess` 允许越界的顶点输入直接返回全 `0` 向量，无需按属性格式为缺失分量填入缺省值 [参考: ext-src\vulkan-docs\chapters\fxvertex.adoc:1147-1158]、[参考: ext-src\vulkan-docs\chapters\shaders.adoc:2195-2208]。
- `VK_KHR_robustness2`（或 `VK_EXT_robustness2`）的 `robustBufferAccess2` 特性要求越界的顶点输入产生 `0` 后仍执行输入提取转换，将缺失的 G、B、A 分量填为 `(0, 0, 1)` [参考: ext-src\vulkan-docs\chapters\shaders.adoc:2310-2312]。vkd3d-proton 与 DXVK 均要求物理设备支持 `robustBufferAccess2` 以满足 D3D 的顶点越界规则 [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:2639-2644]、[参考: ext-src\dxvk\src\dxvk\dxvk_device_info.cpp:1026-1028]。

在 RK3588（Mali-G610，Valhall v10）与 PanVK 上：

- PanVK 的 `CmdBindVertexBuffers2`（`src/panfrost/vulkan/panvk_vX_cmd_draw.c`）记录每个顶点缓冲视图的字节长度，并在构建顶点驱动描述符集（`src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`）时将其写入 `Buffer` 描述符的 `Size` 字段（`src/panfrost/genxml/v10.xml`）。硬件边界检查生效，越界顶点取数不会触发 GPU 页错误（开发板实测内核日志 0 页错误）。
- Mali Valhall v10 硬件的属性加载指令 `LD_ATTR_IMM` 在取数地址超出 `Buffer.Size` 时直接返回 `(0, 0, 0, 0)`，不执行缺失分量补 `1` 的格式提取（开发板实测输入槽 1 绑定 3 分量 `R32G32B32_FLOAT`、视图 `SizeInBytes=24`、`StrideInBytes=12` 并执行 `DrawInstanced(4, 1, 0, 0)` 时，前两个界内顶点读回缓冲值与第四分量 `1.0f`，后两个越界顶点读回 `0,0,0,0`）。`v10.xml` 的 `Attribute` 与 `Buffer` 描述符均无控制越界补缺省分量的硬件位。
- PanVK 物理设备（`src/panfrost/vulkan/panvk_vX_physical_device.c`）报告 `robustBufferAccess` 为真，仅在 `PAN_ARCH >= 11` 报告 `robustBufferAccess2` 为真（v10 上为假，与上游一致 [参考: ext-src\mesa-main\src\panfrost\vulkan\panvk_vX_physical_device.c:643]）；且 PanVK 的运行时与着色器编译均不读取 `enabled_features.robustBufferAccess` 或管线健壮性的 `vertex_inputs` 来改写顶点属性加载指令。

本驱动的图形着色器按阶段独立编译并存入磁盘缓存，编译期不包含输入布局的元素格式与绘制时的动态视图字节长度，因此不在着色器内插桩模拟越界补值；绘制路径对已绑定顶点缓冲的槽原样传递视图字节长度与属性格式。限制：在 Mali v10 上，顶点缓冲越界读取时所有分量均返回 `0`（缺失的 A 分量返回 `0` 而非 `1`）。

## 顶点号与实例号的基值

`SV_VertexID` 不含 `StartVertexLocation` 与 `BaseVertexLocation`，`SV_InstanceID` 不含 `StartInstanceLocation`（功能规范 8.16 与 8.18）；Vulkan 的 `VertexIndex` 在非索引绘制里从 `firstVertex` 起、在索引绘制里是索引值加 `vertexOffset`，`InstanceIndex` 从 `firstInstance` 起。两个基值的换算不在本模块：翻译库 dxil-spirv 在 `fixup_builtin_load` 里把 `SV_VertexID` 译成 `VertexIndex − BaseVertex`、`SV_InstanceID` 译成 `InstanceIndex − BaseInstance` 并声明 `DrawParameters` 能力，DXBC 着色器的两个系统值经同一个转换器进同一处换算 [参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:58-82]；PanVK 在 `firstInstance` 非 0 时把 `base_instance × 步进` 加进逐实例属性的取数地址（`csf/panvk_vX_cmd_draw.c` 的 `emit_vs_attrib`，间接绘制在命令流里改写）。步进率的取数地址按同一规则与 D3D 一致。`-input` 组的 `input_ids`、`input_ids_dxbc`、`input_step` 与 `input_gs` 在 DXIL 与 DXBC 两种着色器、有无几何着色器两条路径上核对（[探针：图形](../../testing/probe-graphics/README.md)）。

## 拒绝项与上限

| 项 | 上限或条件 | 拒绝时的返回 |
|---|---|---|
| 元素数 | 32 | `E_INVALIDARG`（合法性规则） |
| 输入槽 | 32 | `E_INVALIDARG`（合法性规则） |
| 顶点着色器输入签名条目 | 32 | `E_INVALIDARG` |
| 被读取的元素数 | 不超过 `maxVertexInputAttributes`（PanVK v9 起 32） | `E_NOTIMPL` |
| 绑定数 | `maxVertexInputBindings`（PanVK v9 起 32） | `E_NOTIMPL` |
| 属性位置号 | 小于 `max_attributes` 且小于 64 | `E_NOTIMPL` |
| 步进字节数 | 65535（PanVK 的 `maxVertexInputBindingStride`） | `E_NOTIMPL` |
| instance divisor | 不大于 `max_divisor`；`max_divisor` 为 0 时只接受 1 | `E_NOTIMPL` |
| 零 divisor | 实现须报出该能力 | `E_NOTIMPL` |
| 元素的格式字节数 | 非 0（表外取值、名字含 `TYPELESS`、块压缩为 0），被读取与未被读取的元素同样判 | `E_INVALIDARG` |
| 被读取元素的顶点缓冲格式 | 在 47 个允许取值里，且后端对取数格式报 `VERTEX_BUFFER` 缓冲特性（`vertex_buffer_ok` 掩码位为 1） | `E_NOTIMPL` |
| 两个元素的位置号 | 须互不相同 | `E_INVALIDARG` |
| 结果结构指针、能力指针 | 不可为空 | 原因串，`E_INVALIDARG` |

未被读取的元素不拒绝：写一次原因（`element not consumed`），不产生属性，也不占属性个数的上限。被读取元素的格式能力不满足按 `E_NOTIMPL` 拒绝（`unsupported` 为真，与"能力不足返回 `E_NOTIMPL`"的口径相同）；任何元素的格式没有元素字节数按 `E_INVALIDARG` 拒绝（追加偏移算不出来）。两类拒绝都在原因串里写出元素序号、字段与原值；两种拒绝都会使运行时移除设备，运行时一侧通常在此之前已按能力回答拒绝。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 建立对象时复制元素表 | 运行时给的数组在建立入口返回之后可能释放；图形管线状态取用时元素表可能已经释放 | 保存 `pVertexElements` 指针 | 运行时内存的所有权在运行时 |
| 合法性规则只在翻译时判一次 | 建立入口的拒绝会移除设备；建管线状态时判一次已足够 | 建立入口与翻译各判一次 | 开发板实测；与三种状态对象的口径相同 |
| 库引用留到建图形管线状态时回 `E_NOTIMPL` | 参数形式没有错，缺的是管线库；建立时拒绝同样移除设备 | 建立入口拒绝 | 与状态对象同一口径 |
| 能力取自内部设备 | 上限随架构与启用的特性变化 | 在前端写死常量 | 物理设备的属性 |
| 位置号取寄存器号 | D3D 按寄存器连接两级，寄存器号是位置号的最小可用编号，与翻译库的缺省值相同 | 从 0 起按元素次序分配 | [阶段链接与插值](../linkage/design.md)的位置号规则 |
| 顶点变体键的输入表由本模块填 | 阶段链接与插值不读元素表；翻译库按表里的寄存器、掩码、位置号与分量对上顶点输入 | 留空，翻译一律按寄存器号取位置号 | 变体键的定义（[图形阶段编译](../stage-compile/README.md)） |
| 追加偏移按前一元素的终点取整 | D3D 的追加规则相对前一元素；显式偏移可以回退，与槽内范围的最大终点不同 | 一律按槽内最大终点追加 | vkd3d-proton 的 `compute_input_layout_offsets` |
| 步进字节数取槽内最大终点 | 显式偏移回退时步进仍须覆盖全部元素；真正的步进以绘制时的视图为准 | 取最后一个元素的终点 | 绑定描述的含义 |
| 位置号相同时拒绝 | Vulkan 的属性按位置号编号，两项同号无法分别绑定 | 允许同号 | `VkVertexInputAttributeDescription` 的字段 |
| 未被读取的元素忽略 | D3D 允许布局里有着色器不用的元素，共用的输入布局常带被跳过的元素；拒绝使运行时移除设备 | 按 `E_INVALIDARG` 拒绝 | D3D11On12 跳过找不到的元素；vkd3d-proton 同样跳过 |
| 缺元素的输入挂零绑定并绑全零缓冲 | 应用可能读取未由顶点缓冲提供的输入，D3D 规则要求 0；零绑定属性为偏移 0、4 分量 32 位格式，绘制时绑 64 字节设备级全零顶点缓冲（步长 0），在 Mali 上不落入 `NULL_DESCRIPTOR` 固定返回 `(0,0,0,1)` 的分支，确定读出 `(0,0,0,0)` | 绑 `VK_NULL_HANDLE`（Mali 空缓冲描述符返回 `(0,0,0,1)`）；改写着色器把输入替换为 0；保持取值未定义 | DXVK 把输入布局没有提供的输入替换为 0；开发板实测 Mali 空描述符读回 `1.0f` |
| 未绑定槽绑全零缓冲，并把属性换成取零格式且偏移置 0 | 功能规范 8.20 规定未绑定槽读出的每个分量都是 0、缺失的分量不取缺省值；Mali 的 `NULL_DESCRIPTOR` 不看属性格式而返回 `(0,0,0,1)`，且元素的 `AlignedByteOffset` 可超过固定缓冲长度；改绑 64 字节全零缓冲并把偏移置 0 后始终从 `[0, 16)` 读出 `(0,0,0,0)`，槽重绑时一并恢复原格式与原偏移 | 直接绑 `VK_NULL_HANDLE`（vkd3d-proton 与 DXVK 的做法，第四分量读出 1） [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:15067-15073]、[参考: ext-src\dxvk\src\dxvk\dxvk_context.cpp:7831-7836]；仅改属性格式仍绑空缓冲或保留原偏移 | 功能规范 8.20；开发板实测 `input_unbound` 读回 `0,0,0,1065353216`；`csf/panvk_vX_cmd_draw.c` 空缓冲分支 |
| `B8G8R8X8_UNORM` 顶点取数取 `B8G8R8_UNORM` | 缺失的 A 分量按功能规范 19.1.3.3 取 1；3 字节的 BGR 格式读出同样的前三个字节，Vulkan 对缺失的分量填 1；Mali 对这一 pipe 格式报顶点缓冲特性 | 取 4 分量的 `B8G8R8A8`（vkd3d-proton 与 DXVK 的做法，第四分量读出内存里的字节） | 功能规范 19.1.3.3；mesa 的 `pan_format.c`（`RGB8_UNORM`、`BGR1`）；无参考的做法 |
| 格式判定与能力回答同源 | 能力回答不报 IA 位的格式，建管线时被读取同样拒绝；两处调同一个函数，不会各改各的 | 能力回答原样报后端的缓冲特性位（vkd3d-proton 的做法） | 微软格式支持表的 `Input Assembler Vertex Buffer` 一行；PanVK 的缓冲特性 |
| Valhall 上 `RGBA4_UNORM` 的顶点缓冲限制在 `pan_format.c` 修正，`d3d12_format_vertex_table` 保持 47 项规范表 | Valhall 硬件顶点属性取数单元不支持 `RGBA4_UNORM`，从硬件格式表去掉 `PAN_BIND_VERTEX_BUFFER` 同时修正 Vulkan 驱动与 D3D12 能力回答，不引入前端二次特判 | 在 `d3d12_format_vertex_table` 中删除 `B4G4R4A4_UNORM`（混淆规范允许表与具体硬件能力，且 Vulkan 驱动仍误报顶点缓冲位） | 开发板实测 `B4G4R4A4_UNORM` 顶点取数返回全 0；微软格式支持表标为可选；Vulkan 规范不要求 4444 格式支持顶点缓冲 |
| 顶点缓冲越界读取保持硬件原样行为，不在着色器或绘制路径模拟缺失分量补 `1` | Mali Valhall v10 的属性加载单元超出 `Buffer.Size` 时由硬件拦截并返回 `(0,0,0,0)`、不产生页错误，但不具备 `PAN_ARCH >= 11` 才有的 `robustBufferAccess2` 缺失分量补 `1` 硬件能力；图形着色器按阶段独立编译并存入磁盘缓存，编译期不含输入布局元素格式与动态视图字节长度 | 在顶点着色器内注入各槽视图长度推送常量并按元素格式分支补值（破坏按阶段独立编译与磁盘缓存键，每次绘制增加推送数据开销） | 功能规范 8.19.2 与 19.1.3.3；Vulkan 规范 `shaders.adoc` 对 `robustBufferAccess` 与 `robustBufferAccess2` 的规定；上游 PanVK 仅在 `PAN_ARCH >= 11` 报告 `robustBufferAccess2`；开发板实测越界顶点读回 `0,0,0,0` 且 0 页错误 |
| 被读取元素的格式不满足判定回 `E_NOTIMPL`、没有元素字节数回 `E_INVALIDARG` | 前者出自实现的能力与 D3D 的格式表，参数形式没有错；后者是格式取不出元素，追加偏移也算不出 | 两类同码 | 与"能力不足返回 `E_NOTIMPL`"的口径相同；vkd3d-proton 对没有字节数的格式同样拒绝 |
| 能力不足返回 `E_NOTIMPL` | 参数形式没有错，是实现的能力不够 | 返回 `E_INVALIDARG` | 与翻译入口、阶段链接的 `unsupported` 同一口径 |
| 翻译是纯函数 | 图形管线状态在私有内存的对象之外调用它；单测不建设备即可核对全部规则 | 在建立对象时翻译 | 私有内存的大小在建立之前就要回答 |
