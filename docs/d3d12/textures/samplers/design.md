# 采样器的设计

采样器把 D3D12 的过滤、寻址、比较、各向异性、LOD 夹子与边框色落到 PanVK 的硬件采样器描述上。模块分三层：前端把两张 DDI 描述换算成一组采样器参数（"规则"），按架构的编码把参数编成硬件描述，入口把编码结果写进描述符记录或交给根签名。本文档写前端规则与硬件编码；参数结构同时是编码与两个入口的输入。

## 规则

前端的规则在 mesa 的 `src/panfrost/d3d12/d3d12_sampler_rules.h`，全部是 static inline 的纯函数：不做系统调用、不读模块状态、不分配内存、不写日志，只依赖 DDI 头与 `d3d12_texture_rules.h` 的错误结构，不引 Vulkan 头。两个入口是 `d3d12_sampler_params_from_desc`（动态采样器）与 `d3d12_sampler_params_from_static`（根签名里的静态采样器），共有字段经同一个纯函数 `d3d12_sampler_params_common` 换算。

换算按 vkd3d-proton 的写法只换算、不拒绝 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8388-8480]、[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8523-8560]、[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8604-8641]：表外的过滤类型、寻址、比较函数与静态边框色各取缺省值（最近点、重复、从不、透明黑），`Flags` 的未知位忽略。这些字段都由运行时先校验；驱动拒绝只会把运行时收下的描述变成空采样器，或使根签名建不成，运行时随之移除设备。换成缺省值的字段记在参数的 `fixups` 里（"表外取值"一节），调用方每个字段写一行原因。唯一的失败是描述或输出指针为空：经 `struct d3d12_texture_rules_error` 交出字段与原因短语，`HRESULT` 为 `E_INVALIDARG`，输出结构不被写。

### 两张描述

| 描述 | 字段 | 出处 |
|---|---|---|
| 动态采样器 `D3D12DDI_SAMPLER_DESC_0096` | `Filter`、`AddressU`、`AddressV`、`AddressW`、`MipLODBias`、`MaxAnisotropy`、`ComparisonFunc`、边框色的浮点与整数两份（联合体）、`MinLOD`、`MaxLOD`、`Flags` | [SDK: um/d3d12umddi.h:11685-11702] |
| 静态采样器 `D3D12DDI_STATIC_SAMPLER_0100` | 与动态采样器相同的十个字段，边框色换成 `D3D12DDI_STATIC_BORDER_COLOR` 的五个枚举值，另有 `ShaderRegister`、`RegisterSpace`、`ShaderVisibility` | [SDK: um/d3d12umddi.h:12251-12267] |

两个入口的签名：`pfnCreateSampler` 收 `D3D12DDIARG_CREATE_SAMPLER_0096`，静态采样器由根签名保存副本、经 `d3d12_root_signature_static_sampler` 取出（[根签名的参考](../../binding/root-signature/reference.md)）。静态采样器描述里的 `ShaderRegister`、`RegisterSpace` 与 `ShaderVisibility` 是根签名的登记信息，不参与换算。

### 采样器参数

`struct d3d12_sampler_params` 是换算的结果，字段如下。过滤类型、寻址与比较函数的数值取与 Vulkan 相等的那一套，由头文件里的 `static_assert` 与 DDI 枚举逐项核对；归约类型保留 D3D12 的四个取值。

| 字段 | 内容 |
|---|---|
| `filter_min`、`filter_mag`、`filter_mip` | 缩小、放大与 mip 三种过滤，0 是最近点、1 是线性（与 `VkFilter`、`VkSamplerMipmapMode` 相等）。线性缩放与线性的 mip 之间没有耦合：邻级混合只由 `filter_mip` 决定 |
| `reduction` | 归约类型：0 标准、1 比较、2 最小、3 最大 |
| `compare_enable` | 过滤器带比较（归约类型是比较） |
| `compare_func` | 比较函数，0 从不 … 7 总是（与 `VkCompareOp` 相等）。过滤带比较时 `ComparisonFunc` 的 1～8 减 1，其余取值按从不；过滤不带比较时恒为从不，编码不用这一项（"比较函数与归约"一节） |
| `anisotropic` | 各向异性生效：过滤器是各向异性（过滤的位 6 置位且缩小与放大都是线性）并且 `MaxAnisotropy` 不小于 1 |
| `max_anisotropy` | 生效的最大各向异性（1～16）：各向异性生效时取 `MaxAnisotropy` 钳到 16，否则为 1（"各向异性"一节） |
| `lod_bias` | `MipLODBias`，钳到 [-16.0, 15.99] |
| `min_lod`、`max_lod` | `MinLOD` 与 `MaxLOD` 的原值，不钳制 |
| `address_u`、`address_v`、`address_w` | 三种寻址，0 重复 … 4 镜像夹到边（与 `VkSamplerAddressMode` 相等） |
| `border_color` | 边框色的四个分量，浮点与整数两份的联合体 |
| `uint_border_color` | 1 表示边框色按整数取用 |
| `non_normalized_coords` | 1 表示坐标不归一化 |
| `fixups` | 换成缺省值或被忽略的字段，一个字段一位（`D3D12_SAMPLER_FIXUP_*`），供调用方写原因行，编码不读 |

### 过滤

过滤是一个 32 位枚举，位域见 DDI 头的注释：位 0～1 是 mip、位 2～3 是放大、位 4～5 是缩小（都是 0 最近点、1 线性，2 与 3 未用），位 6 是各向异性，位 7～8 是归约类型，位 31 是窄用途的单比特过滤 [SDK: um/d3d12umddi.h:939-995]。解码用 DDI 头的四个宏（`D3D12DDI_DECODE_MIN_FILTER`、`_MAG_FILTER`、`_MIP_FILTER`、`_FILTER_REDUCTION`）与两个判断宏（`_IS_COMPARISON_FILTER`、`_IS_ANISOTROPIC_FILTER`）[SDK: um/d3d12umddi.h:1030-1080]。

头文件的过滤枚举正好是十个过滤组合 × 四个归约类型，共 40 个取值。位域上拼得出但枚举没有的取值（例如只有各向异性位、缩小与放大不是线性）、窄用途的单比特过滤（0x80000000）与表外值仍然按位域解码：缩小、放大与 mip 的过滤类型取 2 或 3 时没有定义，按最近点；归约的四个取值都有定义；各向异性仍按解码宏判定。这类取值记 `FILTER`，原因行写 `Filter` 与 `is not a D3D12 filter value`。vkd3d-proton 同样按位域解码、未定义的过滤类型按最近点 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8388-8414]。

| 过滤组合 | 缩小 | 放大 | mip | 各向异性 |
|---|---|---|---|---|
| `MIN_MAG_MIP_POINT` | 最近点 | 最近点 | 最近点 | 否 |
| `MIN_MAG_POINT_MIP_LINEAR` | 最近点 | 最近点 | 线性 | 否 |
| `MIN_POINT_MAG_LINEAR_MIP_POINT` | 最近点 | 线性 | 最近点 | 否 |
| `MIN_POINT_MAG_MIP_LINEAR` | 最近点 | 线性 | 线性 | 否 |
| `MIN_LINEAR_MAG_MIP_POINT` | 线性 | 最近点 | 最近点 | 否 |
| `MIN_LINEAR_MAG_POINT_MIP_LINEAR` | 线性 | 最近点 | 线性 | 否 |
| `MIN_MAG_LINEAR_MIP_POINT` | 线性 | 线性 | 最近点 | 否 |
| `MIN_MAG_MIP_LINEAR` | 线性 | 线性 | 线性 | 否 |
| `MIN_MAG_ANISOTROPIC_MIP_POINT` | 线性 | 线性 | 最近点 | 是 |
| `ANISOTROPIC` | 线性 | 线性 | 线性 | 是 |

四个归约类型（`STANDARD`、`COMPARISON`、`MINIMUM`、`MAXIMUM`）各带上面十个组合，得到 40 个枚举值 [SDK: um/d3d12umddi.h:1002-1016]。

### 寻址

| D3D12 的取值 | 数值 | 参数里的取值（Vulkan 的数值） |
|---|---|---|
| `WRAP` | 1 | 0 重复 |
| `MIRROR` | 2 | 1 镜像重复 |
| `CLAMP` | 3 | 2 夹到边 |
| `BORDER` | 4 | 3 夹到边框色 |
| `MIRRORONCE` | 5 | 4 镜像夹到边 |

DDI 的枚举从 1 起 [SDK: um/d3d12umddi.h:1094-1104]，Vulkan 从 0 起，换算就是减 1。三个字段中不在 1～5 的取值按重复，各记一位（`ADDRESS_U`、`ADDRESS_V`、`ADDRESS_W`），原因行写各自的字段名。vkd3d-proton 的表外寻址同样按重复 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8416-8433]。

### 比较函数与归约

`D3D12DDI_COMPARISON_FUNC` 有八个取值 `NEVER` 到 `ALWAYS`，数值 1～8 [SDK: um/d3d12umddi.h:1082-1092]。API 一侧的 `D3D12_COMPARISON_FUNC` 另有 `D3D12_COMPARISON_FUNC_NONE`，数值 0 [SDK: um/d3d12.h:1518-1526]。参数里的 `compare_func` 与 `VkCompareOp` 相等，是 0～7，1～8 的换算是减 1。

`ComparisonFunc` 只在过滤带比较时读。带比较的口径是 DDI 头的 `D3D12DDI_DECODE_IS_COMPARISON_FILTER`，即归约类型是比较 [SDK: um/d3d12umddi.h:1070-1071]，覆盖 `COMPARISON_` 开头的 10 个枚举值。结果写进参数的 `compare_enable` 与 `compare_func`，与 vkd3d-proton 的 `compareOp = compareEnable ? vk_compare_op_from_d3d12(ComparisonFunc) : 0` 相同 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8545]：

| 过滤 | `ComparisonFunc` | 结果 |
|---|---|---|
| 不带比较（其余 30 个枚举值） | 任何取值，含 0 | `compare_enable` 为 0，`compare_func` 为从不，不记 `fixups` |
| 带比较 | 1～8 | `compare_enable` 为 1，`compare_func` 为减 1 后的值 |
| 带比较 | 0 或大于 8 | `compare_enable` 为 1，`compare_func` 为从不，比较采样恒得 0；记 `COMPARISON_FUNC`，原因行写 `ComparisonFunc` 与 `is not in 1..8 with a comparison filter, NEVER is used` |

依据：

- 采样器只在比较模式下使用比较函数：普通模式列出的有效状态没有 `ComparisonFunction`，比较模式列出了它 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:20411-20418]、[参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:20426-20428]。D3D12 沿用 D3D11.3 的采样规则 [推断]。
- 开发板实测：探针给不带比较的采样器写 `D3D12_COMPARISON_FUNC_NONE`。根签名的静态采样器（各向异性过滤）交到驱动时 `ComparisonFunc` 仍是 0。运行时不改写这个字段，因此不带比较的过滤收到 0 是常态，不能拒绝。
- 电脑上 WARP 实测（点过滤、各向异性过滤、两种比较过滤，各带 0、1、8、9）：
  - 不带比较的过滤带 0、1、8、9，表内与静态采样器都建成，设备不移除。
  - 比较过滤带 0：表内采样器建成，设备不移除，运行时把它交给驱动。静态采样器在 `D3D12SerializeRootSignature` 返回 `E_INVALIDARG`，驱动收不到。
  - 比较过滤带 9：表内采样器使运行时以 `DXGI_ERROR_INVALID_CALL`（`0x887a0001`）移除设备；静态采样器在序列化时返回 `E_INVALIDARG`。8 以上的取值到不了驱动，驱动按从不换算，作为最后的处理。
- 比较过滤带 0 时 D3D12 没有规定比较结果。本模块取从不，比较采样恒得 0 [推断]。

归约类型保留 D3D12 的四个取值：比较不是 Vulkan 的归约模式，编码时按加权平均加比较函数表达；`MINIMUM` 与 `MAXIMUM` 分别对应 Vulkan 的最小与最大归约。

### 各向异性

位 6 置位且缩小与放大都是线性时过滤器是各向异性，解码宏 `D3D12DDI_DECODE_IS_ANISOTROPIC_FILTER` 的口径就是这两条 [SDK: um/d3d12umddi.h:1068-1072]。过滤枚举里各向异性的取值有 8 个：四种归约（标准、比较、最小、最大）各有 `ANISOTROPIC` 与 `MIN_MAG_ANISOTROPIC_MIP_POINT`。

`MaxAnisotropy` 只在过滤是各向异性时读。结果写进参数的 `anisotropic` 与 `max_anisotropy`，与 vkd3d-proton 相同：`maxAnisotropy` 小于 1 时关各向异性，打开时钳到 16 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8551-8555]、[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8637-8641]。钳制不记 `fixups`：

| 过滤 | `MaxAnisotropy` | 结果 |
|---|---|---|
| 不是各向异性（其余 32 个枚举值） | 任何取值，含 0 | `anisotropic` 为 0，`max_anisotropy` 为 1 |
| 各向异性 | 0 | 关掉各向异性：`anisotropic` 为 0，`max_anisotropy` 为 1 |
| 各向异性 | 1～16 | `anisotropic` 为 1，`max_anisotropy` 取原值 |
| 各向异性 | 大于 16 | `anisotropic` 为 1，`max_anisotropy` 为 16 |

编码在 `anisotropic` 为真且 `max_anisotropy` 大于 1 时才启用各向异性算法：只有各向异性过滤带 2～16 时 `LOD algorithm` 写 Anisotropic，带 0 或 1 时与其它过滤一样写 Isotropic。

依据：

- D3D12 的取值范围是 `D3D12_MIN_MAXANISOTROPY`（0）到 `D3D12_MAX_MAXANISOTROPY`（16）[SDK: um/d3d12umddi.h:18848]、[SDK: um/d3d12umddi.h:18860]。0 在范围之内。
- 采样器状态只在过滤是各向异性时使用 `MaxAnisotropy`（"MaxAnisotropy (when Filter is Anisotropic)"），结构注释写的范围是 0～16 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:7865]、[参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:20417]。D3D12 沿用 D3D11.3 的采样规则 [推断]。
- 开发板实测：`-gsh` 探针的表内点采样采样器给 `MaxAnisotropy=1`，`pfnCreateSampler` 收到的是 0。运行时对非各向异性过滤把这个字段写成 0 再交给驱动 [推断]，因此非各向异性过滤收到 0 是常态，不能拒绝。
- 电脑上 WARP 实测（`SampleGrad` 的梯度在 x 方向 16 个纹素、y 方向 1 个纹素；不做各向异性时取第 4 级 mip，各向异性 N 时取第 log2(16/N) 级）：
  - 非各向异性过滤带 0～16，表内与静态采样器都建成，都取第 4 级，与取值无关。
  - 各向异性过滤带 1、2、4、16，两种采样器分别取第 4、3、2、0 级；带 1 与不做各向异性相同。
  - 各向异性过滤带 0：表内采样器取第 4 级，与带 1 相同；静态采样器取第 6 级（最粗一级）。WARP 自身两条路径不一致，本驱动两条路径都按 1。
  - 任何过滤带 17、64 或 0xFFFFFFFF：表内采样器使运行时以 `DXGI_ERROR_INVALID_CALL`（`0x887a0001`）移除设备；静态采样器在 `D3D12SerializeRootSignature` 回 `E_INVALIDARG`，信息为 "Static sampler: MaxAnisotropy must be in the range [0 to 16]"。16 以上的取值到不了驱动，驱动钳到 16，作为最后的处理。

### LOD 偏置与最小最大 LOD

`MipLODBias` 钳到 SDK 的 [`D3D12_MIP_LOD_BIAS_MIN`, `D3D12_MIP_LOD_BIAS_MAX`]，即 [-16.0, 15.99] [SDK: um/d3d12.h:1081-1082]：大于 15.99 的取值（含正无穷）写 15.99，小于 -16.0 的（含负无穷）写 -16.0，NaN 不能比较，按 0。DDI 头没有这两个常量，规则头按原样写这两个取值（`D3D12_SAMPLER_LOD_BIAS_MIN`、`D3D12_SAMPLER_LOD_BIAS_MAX`）。硬件的 LOD 偏置字段是 16 位有符号定点（8 位小数），表示得了 -16.0。vkd3d-proton 原值交给 Vulkan [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8541]，由 Vulkan 驱动钳制；本驱动直接写硬件字段，在规则层钳到 D3D12 的范围。

`MinLOD` 与 `MaxLOD` 原值写进参数，不钳制也不核大小：运行时保证 `MinLOD` 不大于 `MaxLOD` [推断]。硬件把采样器的 `MinLOD` 与纹理描述的 Minimum LOD（SRV 的 `ResourceMinLODClamp`，见[纹理视图的设计](../texture-views/design.md)的"最小 LOD"）两个下限都套在计算得到的 LOD 上，有效下限是两者的较大者。

### 标志与非归一化坐标

`Flags` 的 0x1 位是整数边框色，0x2 位是不归一化坐标 [SDK: um/d3d12umddi.h:11677-11683]，其余位忽略并记 `FLAGS`（原因行写 `Flags` 与 `has unknown bits, they are ignored`），两个已知位仍然生效。不归一化坐标换成参数里的 `non_normalized_coords`；整数边框色决定边框色联合体取哪一份。

不归一化坐标的组合约束（缩小与放大都是最近点、mip 最近点、无各向异性、寻址夹到边、`MinLOD` 与 `MaxLOD` 为 0）由运行时保证，本层只换坐标标志，不核对组合 [推断]。编码时这一位换成 `normalized_coordinates = 0`，并把 W 的寻址按夹到边处理（PanVK 的 `panvk_sampler_fill_desc` 对不归一化坐标同样忽略 `addressModeW`）。

### 边框色

动态采样器的边框色是四个分量，`UINT_BORDER_COLOR` 置位时按 `UintBorderColor` 取整数，否则按 `FloatBorderColor` 取浮点；四位分量原样收下，不做 0～1 的钳制。静态采样器给的是枚举，五个取值换成四个分量与整数标志：

| `D3D12DDI_STATIC_BORDER_COLOR` | 分量 | 整数 |
|---|---|---|
| `TRANSPARENT_BLACK` | 0, 0, 0, 0 | 否 |
| `OPAQUE_BLACK` | 0, 0, 0, 1 | 否 |
| `OPAQUE_WHITE` | 1, 1, 1, 1 | 否 |
| `OPAQUE_BLACK_UINT` | 0, 0, 0, 1 | 是 |
| `OPAQUE_WHITE_UINT` | 1, 1, 1, 1 | 是 |

枚举的注释里写的就是这五个分量 [SDK: um/d3d12umddi.h:1374-1381]。5 以上的取值按透明黑并记 `BORDER_COLOR`（原因行写 `BorderColor` 与 `is not a static border color, TRANSPARENT_BLACK is used`），与 vkd3d-proton 的 `vk_static_border_color_from_d3d12` 相同 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8461-8480]。

### 表外取值

换算不因字段取值失败。换成缺省值或被忽略的字段记在 `fixups` 里，一个字段一位；`d3d12_sampler_fixup_field` 给出每一位的字段名与原因短语（英文，调用方写进日志行）：

| 位 | 字段 | 条件 | 换算 |
|---|---|---|---|
| `FILTER` | `Filter` | 不是过滤枚举的 40 个取值之一 | 按位域解码，过滤类型 2、3 按最近点 |
| `ADDRESS_U`、`ADDRESS_V`、`ADDRESS_W` | 三种寻址 | 不在 1～5 | 重复 |
| `COMPARISON_FUNC` | `ComparisonFunc` | 过滤带比较且不在 1～8 | 从不 |
| `FLAGS` | `Flags` | 有 0x1、0x2 以外的位 | 忽略这些位 |
| `BORDER_COLOR` | 静态采样器的 `BorderColor` | 不在 0～4 | 透明黑 |

调用方每个字段写一行，写出对象（动态采样器是堆与下标，静态采样器是寄存器与空间）、字段与原值，计数键是入口名加字段名：同一字段只写第一次，不同字段各写一次。描述仍然编码写入。唯一的失败是描述指针或输出指针为空，这时输出结构不写，调用方的私有内存保持调用前的值。

## 编码

编码在 mesa 的 `src/panfrost/d3d12/d3d12_vX_sampler.c`。该文件按 `-DPAN_ARCH=10`、`12`、`13` 各编一份，`d3d12_per_arch()` 把 `pack_sampler` 展开成 `d3d12_v10_pack_sampler`、`d3d12_v12_pack_sampler`、`d3d12_v13_pack_sampler` 三个符号，`d3d12_vX_arch.c` 把三个符号填进各自的函数表（[按架构的模板](../../backend/static-link/design.md)）。

编码的输入是"规则"一节的 `struct d3d12_sampler_params`，不再读 DDI 描述，也不重复换算。产出是一条 32 字节的 Sampler 描述符。三个架构的 Sampler 结构在 genxml 的 `v10.xml`、`v12.xml`、`v13.xml` 里逐字段相同，编码因此没有按架构的分支。

编码不拒绝参数：表外取值已经在规则层换成缺省值，编码收到的参数都在各自的取值范围内。

### 字段

下表按 genxml 的字段名列，位写成"字:位"，字从 0 起。

| 字段 | 位 | 写入值 |
|---|---|---|
| Type | 0:0（4 位） | 缺省值 Sampler（1） |
| Reduction mode | 0:4（2 位） | 标准与比较写 Average（0），最小写 Minimum（2），最大写 Maximum（3）。比较不是归约模式，由比较函数表达 |
| Wrap Mode R | 0:8（4 位） | `address_w` 换成的枚举值；坐标不归一化时写 Clamp to Edge（9） |
| Wrap Mode T | 0:12（4 位） | `address_v` 换成的枚举值 |
| Wrap Mode S | 0:16（4 位） | `address_u` 换成的枚举值 |
| Round to nearest even | 0:21（1 位） | 缩小与放大都是最近点时为假，其余为缺省的真 |
| sRGB override | 0:22（1 位） | 缺省的假 |
| Seamless Cube Map | 0:23（1 位） | 缺省的真 |
| Clamp integer coordinates | 0:24（1 位） | 缺省的假 |
| Normalized Coordinates | 0:25（1 位） | `non_normalized_coords` 为 0 时真 |
| Clamp integer array indices | 0:26（1 位） | 假，与 PanVK 相同 |
| Minify nearest | 0:27（1 位） | `filter_min` 是最近点 |
| Magnify nearest | 0:28（1 位） | `filter_mag` 是最近点 |
| Magnify cutoff | 0:29（1 位） | 缺省的假 |
| Mipmap Mode | 0:30（2 位） | `filter_mip` 是最近点时写 Nearest（0），线性时写 Trilinear（3） |
| Minimum LOD | 1:0（13 位） | `min_lod`，8 位小数的无符号定点 |
| Compare Function | 1:13（3 位） | 过滤带比较时写翻转后的比较函数，不带时写 Never（0） |
| Maximum LOD | 1:16（13 位） | `max_lod`，8 位小数的无符号定点 |
| LOD bias | 2:0（16 位） | `lod_bias`，8 位小数的有符号定点 |
| Maximum anisotropy | 2:16（5 位） | 过滤是各向异性且 `max_anisotropy` 大于 1 时写该值，字段存的是值减 1（16 写成 15）；其余写缺省的 1（编码为 0） |
| LOD algorithm | 2:24（2 位） | 上一行的条件成立时写 Anisotropic（3），其余写 Isotropic（0） |
| Border Color R、G、B、A | 第 4、5、6、7 字的 0～31 位 | 边框色的四个分量，32 位原值 |
| 第三个字 | 3 | 保留，写 0 |

### 寻址

参数里的寻址与 `VkSamplerAddressMode` 同值（0～4），换成本架构的 Wrap Mode 枚举值：

| 参数 | D3D12 的描述 | Wrap Mode |
|---|---|---|
| 0 | WRAP（1） | Repeat（8） |
| 1 | MIRROR（2） | Mirrored Repeat（12） |
| 2 | CLAMP（3） | Clamp to Edge（9） |
| 3 | BORDER（4） | Clamp to Border（11） |
| 4 | MIRRORONCE（5） | Mirrored Clamp to Edge（13） |

坐标不归一化时 W 的寻址被忽略，写 Clamp to Edge。PanVK 的注释写明不归一化坐标只配一维或二维视图、单层单级，处理与此相同。

### 比较函数

过滤带比较时，比较函数按 `VkCompareOp` 的顺序取，再翻转 Less 与 Greater、LessEqual 与 GreaterEqual 两对：硬件的比较方向与枚举相反，PanVK 的 `pan_flip_compare_func` 做同一件事。过滤不带比较时写 Never（0）。

| `compare_func` | 写入的 Compare Function |
|---|---|
| 0 NEVER | Never（0） |
| 1 LESS | Greater（4） |
| 2 EQUAL | Equal（2） |
| 3 LESS_EQUAL | Gequal（6） |
| 4 GREATER | Less（1） |
| 5 NOT_EQUAL | Not Equal（5） |
| 6 GREATER_EQUAL | Lequal（3） |
| 7 ALWAYS | Always（7） |

### 单位与符号

- 三种 LOD 用定点：`Minimum LOD` 与 `Maximum LOD` 是 13 位无符号、8 位小数，`LOD bias` 是 16 位有符号、8 位小数；解包时除以 256。
- 字段不能表示的值由打包函数钳到字段范围内：最小与最大 LOD 的负数、NaN 与负无穷写 0，正无穷与超过 31.996 的取值写 31.996。LOD 偏置的定点范围是 ±127.99，规则层已钳到 [-16.0, 15.99]，编码不再钳。
- `Maximum anisotropy` 的字段存值减 1（genxml 的 `minus(1)` 修饰）：参数 1～16 写成 0～15。
- 边框色是 32 位原值：浮点边框色写浮点数的位表示，整数边框色写整数。字段在描述符里是 uint/float 两用，按取样格式解释；规则层的 `uint_border_color` 只决定取参数的哪一份。
- 比较函数的方向与 `VkCompareOp` 相反，见上一节。

### 与 PanVK 的关系

编码照 PanVK 的 `panvk_sampler_fill_desc`（mesa 的 `src/panfrost/vulkan/panvk_vX_sampler.c`）写：缩放与 mip 的最近点标志、坐标标志、三项 LOD、三种寻址、无缝立方、比较函数与翻转、边框色的四个 32 位分量、归约、各向异性的条件与 `Maximum anisotropy` 的初值逐项相同。

差别有三处：

- 输入不同：PanVK 读 `VkSamplerCreateInfo` 与 `VkClearColorValue`，本编码读采样器参数，换算在规则层完成。
- PanVK 在 YCbCr 转换的色度过滤与亮度不同时建第二份采样器描述符，D3D12 的采样器没有这一项。
- PanVK 的 `VK_SAMPLER_CREATE_NON_SEAMLESS_CUBE_MAP_BIT_EXT` 可以关闭无缝立方，D3D12 没有对应的开关，编码恒写真。

### 默认值

`pan_pack` 先按 genxml 的缺省值填整条描述符，再写上面列出的字段。缺省因此是确定值，不依赖调用方传入的内存：三个寻址 Clamp to Edge，Round to nearest even 真，Seamless Cube Map 真，Normalized Coordinates 真，Clamp integer array indices 真，Mipmap Mode Nearest，Compare Function Never，Maximum anisotropy 1，LOD algorithm Isotropic，四个边框色 0。其中 Clamp integer array indices 由编码改写为假，Round to nearest even 由编码按过滤改写，其余由编码按参数写出。

## 入口

`pfnCreateSampler` 在 `src/panfrost/d3d12/d3d12_sampler.c`，由 `d3d12_descriptor_area.c` 装进设备核心表（0109 版下表内下标 50，原型取 `_0096`）。入口没有返回值：设备、描述或目的句柄为空，目的句柄不在采样器堆里，采样器描述为空，设备没有按架构的函数表，各写一行原因。表外取值按"表外取值"一节换成缺省值，每个字段写一行原因，描述仍然写入。编码成功时把编码结果与保留区一起写进记录，着色器可见的采样器堆由写入函数同步写 GPU 一侧。

### 记录

采样器的描述符记录与其它三类堆一样是 64 字节（模块文档 [描述符堆的记录](../../binding/descriptor-heaps/design.md)的"记录"）。

| 字节 | 内容 | 写入方 |
|---|---|---|
| 0～31 | 32 字节硬件描述，编码的交出结果 | `pfnCreateSampler` |
| 32～55 | 保留区，写 0 | `pfnCreateSampler` |
| 56～63 | 所属描述符堆对象的地址 | 建堆时写入 |

- 写经 `d3d12_descriptor_write`：CPU 侧记录的第 0～55 字节与着色器可见堆 GPU 一侧的第 `index` 个 32 字节同时更新。采样器堆的 GPU 一侧是 [硬件描述 N × 32][保留 N × 32]，第二段不写，保持建堆时的 0。
- 采样器描述为空或设备没有按架构的函数表时记录写 56 字节全零的空描述，不留下半份参数；同一原因只写第一次，之后只计数。目的句柄不在采样器堆里时不写记录：那是别的类型堆的记录。
- 记录区之后的 16 字节视图参数在采样器堆上不使用，建堆时的 0 保持到销毁；描述符拷贝仍然复制这一份（源与目的都是 0）。

### 静态采样器

`d3d12_static_sampler_encode` 收根签名里 `D3D12DDI_STATIC_SAMPLER_0100` 的副本，交出 32 字节硬件描述。它与动态采样器共用规则层的换算，另把静态边框色的五个枚举值换成分量。表外字段按"表外取值"一节换成缺省值，每个字段写一行原因（静态采样器的寄存器与空间、字段与原值），同一字段只写第一次，编码仍然进行。描述或输出为空、设备为空或没有按架构的函数表时写一行原因并回 false，输出（非空时）写 32 字节全零。

根签名建静态采样器集合时逐个调用本函数，结果写进第 3 套集合的内嵌 GPU 内存的第 i × 32 字节（[根签名的设计](../../binding/root-signature/design.md)的"静态采样器集合"）。根签名在建内存之前先核对设备有按架构的函数表，静态采样器因此不会使根签名建不成。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 参数里的过滤类型、寻址与比较函数取 Vulkan 的数值 | 编码直接按 PanVK 的 `pan_pack` 写硬件字段，参数与 Vulkan 的枚举同序，`static_assert` 一次核对 | 参数保存 D3D12 的枚举值、编码时逐项换 | `[SDK: um/d3d12umddi.h:996-1001]` |
| 归约保留 D3D12 的四个取值 | 比较不是 Vulkan 的归约模式，参数要能区分比较与标准 | 归约直接取 Vulkan 的三个模式、比较另立一位 | `[推断]` |
| 表外取值只换算、不拒绝，每个字段写一行原因 | 这些字段由运行时先校验，驱动拒绝只会把运行时收下的描述变成空采样器或使根签名建不成（运行时随之移除设备）；vkd3d-proton 同样只换算 | 按取值范围拒绝（每发现一类运行时照收的取值就要放宽一次） | `[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8388-8480]` |
| LOD 偏置钳到 [-16.0, 15.99]、NaN 按 0 | 两端取 SDK 的 `D3D12_MIP_LOD_BIAS_MIN` 与 `D3D12_MIP_LOD_BIAS_MAX`，硬件字段表示得了这两端；NaN 钳不出有效值 | 原样收下、由编码的定点转换截断 | `[SDK: um/d3d12.h:1081-1082]` |
| 最小与最大 LOD 不核大小 | 运行时的描述有效，驱动侧的额外拒绝会拒掉能建出的采样器 | 驱动侧核对 `MinLOD <= MaxLOD` | `[推断]` |
| `ComparisonFunc` 只在比较过滤时读；比较过滤带 1～8 以外的取值按从不 | D3D12 只在比较模式下使用这个字段，应用给其它过滤写 `D3D12_COMPARISON_FUNC_NONE`（0），运行时原样交给驱动；比较过滤带 0 的表内采样器运行时不拒绝；vkd3d-proton 的表外比较函数按从不 | 不论过滤都核 1～8（开发板上带 0 的静态采样器使根签名无法创建） | `[SDK: um/d3d12.h:1518]`、开发板实测、WARP 实测、`[参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:3900-3923]` |
| `MaxAnisotropy` 只在各向异性过滤时读；0 关掉各向异性，大于 16 钳到 16 | 与 vkd3d-proton 相同；D3D12 只在各向异性过滤时使用这个字段，运行时对其它过滤交来 0 | 不论过滤都核 1～16（开发板上点采样采样器的记录因此写空、静态采样器使根签名建不成） | `[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8551-8555]`、开发板实测 |
