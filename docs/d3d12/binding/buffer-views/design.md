# 缓冲视图的硬件编码

本文件写一条缓冲描述符怎样编成 32 字节的硬件描述符，以及 CBV、原始缓冲、结构化缓冲、类型化缓冲、UAV 计数器、加速结构 SRV 与空视图怎样取值并写入堆。

硬件描述符的长度是 `D3D12_BIND_HW_DESCRIPTOR_BYTES`，取值 32。`out` 指向调用方提供的这 32 字节。三个函数都写满这 32 字节。

函数放在 `d3d12_vX_views.c`。该文件按 `-DPAN_ARCH=10`、`12`、`13` 各编一份，编进 `d3d12umd_arch_v10`、`d3d12umd_arch_v12`、`d3d12umd_arch_v13`。`d3d12_vX_arch.c` 把四项填进 `struct d3d12_arch_funcs`。设备对象里已有选好的表（`arch_funcs`）。架构无关的代码经 `d3d12_arch_get()` 取表后调用，不引用带架构后缀的名字。

## 编码

四项的 `pipe_format` 取值是 `enum pipe_format`。

### 缓冲

`pack_buffer(address, size, out)` 打一条 Buffer。

类型用缺省值 Buffer。缓冲种类用缺省值 Simple。步长与格式转换保持 0。地址与字节数由参数写入。

字节数是 32 位。v12 与 v13 的 Buffer 另有 Size hi。这一项不写 Size hi，高位保持 0。

CBV 的字节上限是 65536。辅助数组不超过 1000000 个下标，每个下标 32 字节。这两种字节数都放得进 32 位。

PanVK 的 `write_buffer_desc` 在 v9 及以后也只写地址与字节数，缓冲种类同样用缺省的 Simple。

### 空描述符

`pack_null(out)` 打一条 Null。

类型号 Null 的值是 0。这条描述符没有其它字段。32 字节全为 0。清零的内存就是空描述符。

### 类型化缓冲

`pack_texel_buffer(pipe_format, address, elements, out)` 调用该架构的 `pan_buffer_texture_emit`。

传入的视图只有三项：pipe 格式、元素个数、基址。ASTC 尺寸与偏移为 0。

产出仍是一条 Buffer。缓冲种类是 Structure。步长是该格式的元素字节数。格式转换的内存格式是格式表里的硬件格式号，Raw 为假。

字节数是元素个数乘步长。v10 的 Size 是 32 位。v12 与 v13 把这个乘积分成 Size 与 Size hi。

`pan_buffer_texture_emit` 里两个乘数都是 32 位，乘积先按 32 位计算，再写入 64 位的字节数。因此当乘积不超过 2^32−1 时，Size hi 为 0。类型化缓冲的元素上限是 2^27。元素最大 16 字节时，乘积是 2^31，放得进 32 位，Size hi 为 0。

PanVK 的 `CreateBufferView` 在 v9 及以后用同一次调用编出 texel 缓冲。

### 格式是否支持

`texel_buffer_format_supported(pipe_format)` 按本架构的格式表判定。

当格式号大于等于 `PIPE_FORMAT_COUNT` 时，返回假。

当格式是 `PIPE_FORMAT_NONE` 时，返回假。格式表给 NONE 标了 `PAN_BIND_TEXEL_BUFFER`。PanVK 的 `get_buffer_format_features` 在查看这一位之前就把 NONE 判为不支持。未指定格式不作为类型化缓冲。

当硬件格式号为 0 时，返回假。0 表示表里没有这项。

其余格式看 `PAN_BIND_TEXEL_BUFFER`。这一位为 1 时返回真。

v7 起，32 位 NORM 不再带这一位。深度格式与压缩格式的表项也不带这一位，因此返回假。

PanVK 还会用物理设备上的压缩格式能力位再滤一次。本函数没有物理设备，不查那一位。表里的压缩格式本来就没有 `PAN_BIND_TEXEL_BUFFER`，判定结果与那一次过滤相同。

调用 `pack_texel_buffer` 之前先调用本函数。本函数回假时，不要把该格式交给打包。

## 视图入口

三个入口在 `d3d12_buffer_view.c`。`d3d12_descriptor_area.c` 把它们装进设备核心表。入口没有返回值，不调用 `pfnSetErrorCb`。

目的句柄必须落在已经建成的 CBV/SRV/UAV 堆里，下标由 `d3d12_descriptor_heap_from_cpu_handle` 得出。句柄为 0，或不属于这类堆时，写出句柄，不改任何记录。描述指针或设备句柄为空时同样只写原因。

写入经 `d3d12_descriptor_write`。载荷 56 字节：前 32 字节是硬件描述符，后 24 字节是辅助数组的前 24 字节。着色器可见堆因此同步写 GPU 上的硬件描述符数组与辅助数组。辅助数组每个下标的后 8 字节保持 0。设备上的函数表或 `pack_buffer` 为空时，原始缓冲与结构化缓冲写入空描述符并写出原因。`pack_texel_buffer` 为空时，类型化缓冲同样写入空描述符并写出原因。

硬件描述符由设备建设时选好的函数表编出。调用方不按架构分支。

### 视图参数

每条描述符另写 16 字节的视图参数（布局见[描述符堆的视图参数](../descriptor-heaps/design.md#视图参数)）。这一份在描述符写完之后单独写，空描述符写成六项全 0：同一底上先写过的非空参数不留下。

| 视图 | 类别 | 格式 | 标志 | 元素字节数 | 首元素 | 元素个数 |
|---|---|---|---|---|---|---|
| CBV | `CBV` | `UNKNOWN` | 0 | 1 | 0 | `SizeInBytes` |
| 原始 SRV / UAV | `SRV_RAW` / `UAV_RAW` | 描述里的格式 | RAW（1） | 4 | `FirstElement` | `NumElements` |
| 结构化 SRV / UAV | `SRV_STRUCTURED` / `UAV_STRUCTURED` | `UNKNOWN` | 0 | 步长 | `FirstElement` | `NumElements` |
| 类型化 SRV / UAV | `SRV_TYPED` / `UAV_TYPED` | 描述里的格式 | 0 | 格式的元素字节数 | `FirstElement` | `NumElements` |

类型化的硬件基址按 64 字节对齐，视图参数里的首元素仍是描述给出的 `FirstElement`：这是元素窗口的起点，不是对齐后的基址。

首元素超过 2^32−1，或元素字节数超过 65535 时，视图参数写成空，并写出堆、下标、资源、元素字节数与首元素。硬件描述符仍按原值写入。结构化缓冲的步长上限是 2048 [SDK: um/d3d12.h:1196]，这两个界只有非法或极端的描述才越得过。

### 常量缓冲

`BufferLocation` 为 0 时写入空描述符，不写原因，也不再看 `SizeInBytes`。

地址非 0 时，下面四项任一成立都写入空描述符并写出原因，次序固定：

1. `BufferLocation` 不是 256 的倍数。
2. `SizeInBytes` 为 0。
3. `SizeInBytes` 不是 256 的倍数。
4. `SizeInBytes` 大于 65536。

四项都不成立时，`pack_buffer(BufferLocation, SizeInBytes)`。辅助 24 字节为 0。`Padding` 不参与计算。CBV 不查找资源对象。

### 维度

SRV 与 UAV 先看 `ResourceDimension`，再读缓冲那一支联合体。纹理与加速结构的联合体不是缓冲，不能先读 `Buffer`。

| 维度 | 结果 |
|---|---|
| 1（`BUFFER`） | 按下面的缓冲规则写入 |
| 2～5（纹理） | 交给[纹理视图](../../textures/texture-views/design.md)的缓存：换算视图参数、取视图，把描述与辅助字节写进记录，另写 16 字节视图参数 |
| 6（加速结构），SRV | 按"加速结构视图"写入：地址写进辅助 16～23 字节，硬件描述符写空描述符 |
| 6（加速结构），UAV | 加速结构只有 SRV，写出 `ResourceDimension` 与 “is an acceleration structure”，写入空描述符 |
| 0、7 以及其余取值 | 写出 `ResourceDimension` 与 “is not BUFFER (1)”，写入空描述符 |

同一维度只写第一次。SRV 与 UAV 各计各的。

### 加速结构视图

SRV 的加速结构维度只读 `RaytracingAccelerationStructure.Location`，不读资源句柄，也不读描述里的其余字段：

- 硬件描述符一律写空描述符（`pack_null`）。加速结构的 64 位地址写进辅助数组的第 16～23 字节，与 UAV 计数器的地址是同一格；加速结构 SRV 没有计数器，两种视图不会落在同一下标。
- 地址为 0 是空 SRV：辅助字节写 0，不写原因。着色器入口判空，地址 0 不会被读。
- 地址非 0 但不是 256 字节的倍数时写空描述符并写一行原因，写出堆、下标与地址原值。对齐值取自 `D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT`。
- 视图参数写成空。翻译库按第 2 套 0 号的辅助数组读这一格，见[资源访问降低](../../shaders/resource-lowering/design.md)的"描述符表"。

加速结构只有 SRV。UAV 的加速结构维度按种类拒绝，写空描述符并写原因。

纹理维度的资源须是已经建出的三种纹理之一。视图参数（维度、格式、mip 与层的范围、平面、分量映射）的校验在纹理视图的规则头，视图由它的缓存建出；本文件只看维度分派。SRV 的硬件描述符取视图的纹理描述，UAV 取存储描述；辅助 24 字节全为 0（最小 LOD 写在纹理描述的 Minimum LOD 里，见[纹理视图的设计](../../textures/texture-views/design.md)的"最小 LOD"）；最小 LOD 高过视图最后一级的 SRV 按拒绝写空描述。纹理的无序访问视图不读计数器：DDI 的计数器字段与纹理维度的 mip 与层起点共用一段内存，带计数器的纹理 UAV 由运行时拒绝；那几个字节按 mip 与层的起点解释，越界时按范围拒绝。

### 空视图

维度是缓冲且 `hDrvResource` 为空时，硬件描述符写空，辅助 24 字节为 0，不写原因。格式、元素、步长、`Flags` 与计数器句柄都不读。空的 UAV 即使计数器句柄非空，也不写计数器原因。

### 原始缓冲与结构化缓冲

资源必须已经建成，并且描述的类型是缓冲。范围用描述里的 `Width`，不用分配按 64 KiB 补上的尾部。

未知的 `Flags` 位（RAW 的值是 1，其余位都算未知）写入空描述符并写出 `flags`。

| 条件 | 元素字节数 | 硬件描述符 |
|---|---|---|
| `Flags` 带 RAW，格式是 `DXGI_FORMAT_R32_TYPELESS`，步长为 0 | 4 | `pack_buffer(资源地址 + FirstElement × 4, NumElements × 4)` |
| 步长非 0，格式是 `DXGI_FORMAT_UNKNOWN`，不带 RAW | 步长 | `pack_buffer(资源地址 + FirstElement × 步长, NumElements × 步长)` |

辅助数组的 0～7 字节是两个 32 位字：`0` 与上面的字节数。硬件地址已经加上元素偏移，辅助里的偏移因此是 0。8～15 字节为 0。没有计数器时，16～23 字节为 0。存储缓冲对齐为 4 时，翻译库不读 0～7 字节；这里仍然按这个口径写入。

`FirstElement` 或 `NumElements` 与元素字节数相乘溢出、偏移加资源地址溢出、字节数超过 32 位，或 `[偏移, 偏移 + 字节数)` 越出 `Width` 时，写入空描述符并写出资源、`Width`、`FirstElement`、`NumElements` 与元素字节数。

RAW 的格式或步长不符合上表、步长非 0 但格式不是 `UNKNOWN`、格式与步长都表示“什么都不是”时，写入空描述符并写出格式、步长与 `Flags`。

### 分量映射

只存在于 SRV。`Shader4ComponentMapping` 不是 `0x1688` 时，每台设备写一行 `Shader4ComponentMapping=0x… is not 0x1688, ignored`，然后按其余字段继续。缓冲描述符没有分量映射，这一字段不改变硬件描述符，也不改变辅助 24 字节。`0x1688` 是四个分量依次来自内存分量 0、1、2、3。

### 类型化缓冲

当格式不是 `DXGI_FORMAT_UNKNOWN`、步长为 0、且 `Flags` 不含 RAW 时，这条视图是类型化缓冲。

元素字节数 `s` 来自 `d3d12_format_element_bytes`。pipe 格式来自 `d3d12_format_to_pipe`。

当 `s` 为 0，或 pipe 格式是 `PIPE_FORMAT_NONE`，或本架构的 `texel_buffer_format_supported` 返回假时，写入空描述符。日志写出堆、下标、资源、格式、步长、`Flags`、pipe 格式与元素字节数。

其余情况按下面计算。`k` 是 64 除以 `s` 与 64 的最大公约数。`e` 是 `FirstElement` 除以 `k` 的余数。基址是资源地址加上 `(FirstElement − e) × s`。

`pack_texel_buffer` 的参数是 pipe 格式、基址、以及 `e + NumElements`。

辅助数组的 8～15 字节是两个 32 位字：`e` 与 `NumElements`。0～7 字节为 0。没有计数器时，16～23 字节为 0。

资源地址按 64 KiB 对齐。`(FirstElement − e)` 是 `k` 的倍数，因此 `(FirstElement − e) × s` 是 64 的倍数。基址按 64 字节对齐。

范围仍用 `FirstElement` 与 `NumElements` 核对 `Width`。乘积溢出，或 `(e + NumElements) × s` 超过 32 位时，写入空描述符并写出原因。

当 `R32_TYPELESS` 不含 RAW 且步长为 0 时，它属于类型化缓冲。它没有 pipe 格式，因此写入空描述符。

### UAV 计数器

当 `hDrvCounterResource` 非空，且主资源也非空时，计数器地址是计数器资源地址加上 `CounterOffsetInBytes`。这个 64 位地址写入辅助数组的 16～23 字节。主视图仍按原始、结构化或类型化写入。

下面两项任一成立时，整条描述符写入空，并写出计数器资源与 `CounterOffsetInBytes`：

1. `CounterOffsetInBytes` 不是 4096 的倍数。
2. `CounterOffsetInBytes` 加 4 越过计数器资源的 `Width`。

计数器资源必须已经建成，并且类型是缓冲。主视图本身不合法时，同样整条写入空。计数器地址不保留。

空视图不读计数器。主资源为空时，即使计数器句柄非空，也不写原因。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 四项放进按架构的函数表 | 建设备时已经按 GPU 选出一张表。之后的视图入口只经这张表调用 | 每个调用方再按架构 switch | [推断] |
| `pack_buffer` 只写地址与 32 位字节数，Size hi 保持 0 | 与 PanVK `write_buffer_desc` 在 v9 及以后的写法相同。CBV 与辅助数组的字节数都不超过 32 位 | 把字节数拆进 Size hi | [推断] |
| 类型化缓冲直接调用 `pan_buffer_texture_emit` | 步长、硬件格式与字节数的拆分与 PanVK `CreateBufferView` 相同，不在前端再写一份 | 在 `d3d12_vX_views.c` 里用 `pan_pack` 重写一遍 | [推断] |
| 格式判定只读本架构的格式表 | 编码函数没有物理设备，不能查询 GPU 的压缩格式能力位 | 把判定推迟到建成 PanVK 物理设备之后 | [推断] |
| `PIPE_FORMAT_NONE` 回假 | 格式表给它标了 texel 位。未指定格式若返回真，类型化缓冲会把它编进去 | 只看 `PAN_BIND_TEXEL_BUFFER`，NONE 返回真 | [推断] |
| 原始与结构化的辅助偏移写 0 | 硬件地址已经是资源地址加元素偏移。辅助 0～7 字节只留 `{0, 字节数}`，与翻译库在存储缓冲对齐为 4 时不读这一段的口径一致 | 把元素偏移再写进辅助 | [推断] |
| 分量映射不写入缓冲描述符 | Buffer 描述符没有分量字段。非缺省值每台设备说明一次后忽略 | 因映射不是缺省值就拒绝视图 | [推断] |
| 类型化基址退到 64 字节边界 | PanVK 的 texel 缓冲对齐是 64 字节。元素偏移 `e` 写入辅助 8～15 字节，着色器从对齐后的缓冲里取到视图的第一个元素 | 把未对齐的地址交给 `pack_texel_buffer` | [推断] |
| 不支持的格式写入空描述符 | 没有 pipe 格式，或本架构不能把该格式当作 texel 缓冲时，打包会写出错误的格式号 | 按原始缓冲写入 | [推断] |
| 计数器地址放在辅助 16～23 字节 | 翻译库从这里读 64 位地址。计数器不另建硬件描述符 | 为计数器单独编一条 Buffer | [推断] |
| 计数器不合法时整条写入空描述符 | 主视图与计数器在同一条记录里。保留主视图会留下仍可使用、但计数器无效的 UAV | 主视图仍然写入，计数器地址写 0 | [推断] |
| 加速结构 SRV 的地址放在辅助 16～23 字节，硬件描述符写空 | 加速结构 SRV 没有计数器，这一格与计数器的地址共用；翻译库按 `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 从这里读裸地址，与 vkd3d-proton 写辅助缓冲里裸地址的做法相同 | 为加速结构单独编一条硬件描述符，或单独留一格 | [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:6690-6720] |
| 加速结构只有 SRV | 第一阶段只实现内联光线查询，没有光追管线，也没有 UAV 形态的加速结构 | UAV 的加速结构按 SRV 一并写入 | [推断] |

## 术语

| 术语 | 定义 |
|---|---|
| 硬件描述符 | 交给 GPU 的 32 字节。记录的 0～31 字节放这一份。 |
| 函数表 | `struct d3d12_arch_funcs`。一个架构一份，由 `d3d12_arch_get()` 按架构号返回。 |
| texel 缓冲 | 带 pipe 格式的缓冲。硬件上是种类为 Structure 的 Buffer，步长等于元素字节数。 |
