# 根签名的设计

上级：[根签名](README.md)。接口与日志行见 [reference.md](reference.md)，单测见 [testing.md](testing.md)。

## 概述

根签名是着色器访问资源的布局：每个根参数占推常量里的固定位置，命令列表按位置把描述符表、根常量与根描述符写进去。驱动只保存布局，不建 Vulkan 的管线布局，也不访问硬件资源表。

- 私有内存由运行时分配：运行时先调用 `pfnCalcPrivateRootSignatureSize` 取得字节数，分配后把指针经句柄传入 `pfnCreateRootSignature`。驱动不另行分配，`pfnDestroyRootSignature` 也不释放。
- 求大小的函数与创建函数共用一份布局规划。当两者各计算一遍时，任何一处取值不同都会写到分配范围之外。因此，两处调用同一个规划函数（`d3d12_rsig_plan`）。

## 版本与参数结构

| 版本 | `Version` 取值 | 参数上的意义 |
|---|---|---|
| 1.0 | 0x1 | 描述符范围与根描述符上的 `Flags` 无意义，运行时填 0 |
| 1.1 | 0x2 | 两处 `Flags` 有效 |
| 1.2 | 0x3 | 两处 `Flags` 有效 |

- 版本号在 `D3D12DDIARG_CREATE_ROOT_SIGNATURE_0100` 的 `Version` 字段，参数结构在联合体成员 `pRootSignature_1_2` [SDK: um/d3d12umddi.h:12279]。
- 头文件的 `D3D12DDI_ROOT_SIGNATURE_VERSION` 只列出 1.1（0x2）与 1.2（0x3），没有 1.0 的成员 [SDK: um/d3d12umddi.h:3743-3747]。1.0 的取值 0x1 是 D3D12 API 的 `D3D_ROOT_SIGNATURE_VERSION_1`（与 `D3D_ROOT_SIGNATURE_VERSION_1_0` 同值）[SDK: um/d3d12.h:2479-2480]。因此，驱动接受 0x1（D3D12 API 的 1.0）、0x2 与 0x3 三个取值，其余取值拒绝。
- 本驱动报告的 DDI 版本是 0110，设备核心表 0109 版的三项取 0100 版原型 [SDK: um/d3d12umddi.h:13521]。三个版本共用同一份参数结构：参数是 `D3D12DDI_ROOT_PARAMETER_0013`，静态采样器是 `D3D12DDI_STATIC_SAMPLER_0100` [SDK: um/d3d12umddi.h:12269]。
- 1.0 版不看描述符范围与根描述符上的 `Flags`。当运行时在 1.0 版把两处填 0 时，驱动按 1.1 版的规则核对这两处会得出错误结论。因此，驱动在 1.0 版跳过这两处核对，按原样复制取值。

## 布局

推常量分成三段。段与段按固定次序排列，段内按根参数的声明次序排列。

| 段 | 根参数类型 | 占用 | 放什么 |
|---|---|---|---|
| 1 | CBV、SRV、UAV 根描述符 | 每个 2 个双字 | 64 位 GPU 地址，着色器按全局地址访问 |
| 2 | 根常量（`32BIT_CONSTANTS`） | `Num32BitValues` 个双字 | 常量的内容本身 |
| 3 | 描述符表（`DESCRIPTOR_TABLE`） | 每张表 1 个双字 | 堆内偏移，着色器据此算描述符下标 |

翻译库把每个根描述符做成推常量块开头的一个成员，类型是两个 `u32`；根常量字做成随后的 `u32` 成员 [参考: ext-src\dxil-spirv\dxil_converter.cpp:2988-3015]。根描述符每个占 2 个双字。当根描述符夹在根常量中间时，成员偏移与双字起点对不上。因此根描述符集中在块首，根常量与表偏移排在其后。vkd3d-proton 按同一次序填写：先根描述符，再根常量，最后每张表 1 个双字 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:674-731]。

- 第 i 个根描述符（i 从 0 起，只数根描述符，按声明次序）的推常量起点是 `2×i`。`d3d12_root_signature_root_descriptor_index` 返回这个 i。翻译库把 i 当作该根描述符的 `root_constant_index`，不再加根描述符个数 [参考: ext-src\dxil-spirv\dxil_spirv_c.h:315-318]；[参考: ext-src\dxil-spirv\dxil_converter.cpp:2151]。
- 根常量与描述符表的字序号从第 1 段之后起算。第 1 段之后的第一个字是 0。根常量返回自己第一个字的序号。描述符表返回表偏移那个字的序号。`d3d12_root_signature_root_constant_word` 返回这个序号。翻译库把该序号直接写入描述符表的 `root_constant_index`，或根常量的 `offset_in_words`，再自行加上根描述符的个数 [参考: ext-src\dxil-spirv\dxil_converter.cpp:1520]；[参考: ext-src\dxil-spirv\dxil_converter.cpp:2564]。
- 参数不是根描述符时，根描述符查询返回失败，不写序号。参数是根描述符时，字序号查询返回失败，不写序号。下标越界或根签名为空时同样失败。
- 合计不得超过 64 个双字（256 字节）。PanVK 的推常量上限是 256 字节 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:830]。两者取值相同，因此布局可以直接交给推常量，不需要另行分配上传内存。
- 当合计超过 64 个双字时，创建失败，返回 `E_INVALIDARG`。日志按声明次序累计，写出越界的参数序号、它占用的双字数与累计双字数。三段重排不改变合计，也不改变这行日志。
- 描述符表另记整张表的描述符个数：每个范围的起点按 `OffsetInDescriptorsFromTableStart` 累加，取 `0xFFFFFFFF`（`D3D12DDI_DESCRIPTOR_RANGE_OFFSET_APPEND`）时紧随前一个范围。表里有范围的 `NumDescriptors` 为 `0xFFFFFFFF`（无界范围）时，整张表记为无界。

声明次序为描述符表、8 个根常量、CBV、UAV 时，推常量里的位置是：CBV 起点 0（第 0 个根描述符），UAV 起点 2（第 1 个根描述符），根常量起点 4（字序号 0），描述符表起点 12（字序号 8）。合计 13 个双字。

声明次序为描述符表、3 个根常量、CBV、描述符表、UAV 时，三段的起点是：根描述符段 0（CBV 序号 0，UAV 序号 1），根常量段 4（字序号 0），描述符表段 7（两张表的字序号是 3 与 4）。合计 9 个双字。

## 私有内存

对象是一段连续内存，分四段，带静态采样器时在末尾还有第五段：

| 段 | 内容 | 大小 |
|---|---|---|
| 头部 | 版本、节点掩码、`Flags`、各段的位置与计数、推常量占用、静态采样器集合与内嵌 GPU 内存的句柄、总字节数 | 固定 |
| 根参数表 | 每个参数的布局：类型、可见性、推常量起点与占用、类型专有字段 | 参数个数 × 每项 |
| 描述符范围表 | 各参数的表里的全部范围，按参数次序连续存放 | 范围总数 × 每项 |
| 静态采样器表 | 静态采样器的副本 | 采样器个数 × 每项 |
| 内嵌堆存储 | 第 3 套集合的内嵌 GPU 内存：`d3d12_heap` 的堆对象存储 | 只在带静态采样器时，`d3d12_heap_private_size()` |

- 各段之间按 8 字节对齐；内嵌堆存储按 16 字节对齐，与描述符堆的内嵌写法相同。
- 各段用头部记下的偏移取用，段与段之间用下标互相引用（例如参数记下自己的第一个范围在范围表里的下标），不用指针。这样对象可以在私有内存里整体搬动，也不会因为指针指向自身而在跨架构比较时失真。集合与内嵌堆的句柄是仅有的两个指针：它们指向本对象之外的对象（后端集合与核心层分配），销毁按它们交回资源。
- 对象对外不透明：其他模块经 `d3d12_root_signature_get_layout`、`d3d12_root_signature_parameter`、`d3d12_root_signature_parameter_range`、`d3d12_root_signature_static_sampler`、`d3d12_root_signature_static_sampler_set`、`d3d12_root_signature_root_descriptor_index`、`d3d12_root_signature_root_constant_word` 读取，不直接访问字段。限制：查询函数只接受已建成的根签名，且根签名在 `pfnDestroyRootSignature` 之前保持有效；静态采样器集合的指针随 `pfnDestroyRootSignature` 失效。

## 静态采样器集合

根签名带静态采样器时，建立按固定次序做三件事：建一块 N × 32 字节的内嵌 GPU 内存并映射，逐个编码写入，经后端表建第 3 套外部描述符集。N 是静态采样器的个数。没有静态采样器时三样都不建：运行时在建设备时建一个 0 参数、0 静态采样器的空根签名（开发板实测：`Version=1_2 (0x3) NumParameters=0 NumStaticSamplers=0 Flags=0x00000000 NodeMask=1`），它不分配 GPU 内存。

- 先核对设备有按架构的函数表（编码要 `pack_sampler`）且后端表有 `heap_set_create`，缺一项时在建内存之前写原因并回 `E_FAIL`。
- 内嵌 GPU 内存经堆模块的 `d3d12_heap_create_embedded` 建立（[堆](../../memory/heaps/design.md)）：堆描述固定为 L0 与写合并、只当缓冲用、节点 1，建立、映射一次并把映射到的内存全部清零；描述符堆的着色器可见堆用同一个函数。堆对象的存储放在私有内存末段（上一节的第五段）。
- 编码：第 i 个静态采样器（声明次序，从 0 起）经 `d3d12_static_sampler_encode`（[采样器](../../textures/samplers/design.md)）编成 32 字节硬件描述，写进映射内存的第 i × 32 字节。采样器描述的表外取值（过滤、寻址、比较函数、标志与边框色）由编码函数换成缺省值并写原因，不使根签名建不成：这些字段由运行时先校验，驱动拒绝会使运行时移除设备，vkd3d-proton 同样只换算（[采样器](../../textures/samplers/design.md)的"表外取值"）。前一条已核对函数表，编码因此不会失败。
- 外部集合：经后端表 `heap_set_create` 建，套号是 `D3D12_BIND_SET_STATIC_SAMPLERS`（3，mesa 的 `src/panfrost/d3d12/d3d12_bind_layout.h`），GPU 地址是内嵌内存的起点，描述符个数是 N。第 3 套布局的绑定 i 就在集合内存的第 i × 32 字节（[硬件资源表接入](../heap-tables/design.md)）。
- 查询 `d3d12_root_signature_static_sampler_set` 把集合的不透明指针交给命令列表与绑定一侧：换根签名之后，把第 3 套设为这个结果重新绑定。指针随 `pfnDestroyRootSignature` 失效。
- 失败与收尾：没有函数表或建集合的入口回 `E_FAIL`（什么都没建）；内嵌内存建立或映射失败回 `E_OUTOFMEMORY`（堆模块写出步骤与原始 HRESULT 并收尾，根签名再写一行）；集合建立失败回 `E_FAIL`，先拆已经建出的集合，再经 `d3d12_heap_destroy_embedded` 解除映射并销毁内嵌堆。头部的两个句柄保持清零，存活计数不变，原因写出根签名、地址与取值。
- 销毁按建立的相反次序：先经 `heap_set_destroy` 拆集合，再经 `d3d12_heap_destroy_embedded` 解除映射并销毁内嵌堆，然后存活计数减一。集合的建成行与拆除行每次都写：命令列表一侧按根签名换用集合，出问题时要从一轮日志对出根签名与集合。

## 校验

校验分两类：拒绝（返回 `E_INVALIDARG`，写一行原因）与只写一行（继续创建）。

| 对象 | 字段 | 条件 | 结果 |
|---|---|---|---|
| 入参 | `pArgs` | 为空 | 拒绝 |
| 入参 | `Version` | 不是 0x1、0x2、0x3 | 拒绝 |
| 入参 | `pRootSignature_1_2` | 为空 | 拒绝 |
| 根签名 | `NumParameters` | 超过 64 | 拒绝 |
| 根签名 | `pRootParameters` | 参数个数大于 0 而指针为空 | 拒绝 |
| 根签名 | `NumStaticSamplers` | 超过 2032 | 拒绝 |
| 根签名 | `pStaticSamplers` | 采样器个数大于 0 而指针为空 | 拒绝 |
| 根签名 | `Flags` | 有头文件之外的位 | 只写一行 |
| 根签名 | `Flags` | 含 `LOCAL_ROOT_SIGNATURE` 且含 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` 或 `SAMPLER_HEAP_DIRECTLY_INDEXED` | 拒绝，返回 `E_INVALIDARG` |
| 根参数 | `ParameterType` | 不在描述符表、根常量、CBV、SRV、UAV 之内 | 拒绝 |
| 根参数 | `ShaderVisibility` | 不在 0～7 之内 | 拒绝 |
| 描述符表 | `NumDescriptorRanges` | 各表累计的范围个数放不进 `UINT`（范围在对象里按 `UINT` 下标取用），在读这张表的范围之前判定 | 回 `E_OUTOFMEMORY` |
| 描述符表 | `pDescriptorRanges` | 范围个数大于 0 而指针为空 | 拒绝 |
| 范围 | `RangeType` | 不在 SRV、UAV、CBV、SAMPLER 之内 | 拒绝 |
| 范围 | `Flags` | 1.1 版起有头文件之外的位 | 只写一行 |
| 范围 | `NumDescriptors` | 为 `0xFFFFFFFF`（无界范围） | 只写一行，整张表记为无界 |
| 根常量 | `Num32BitValues` | 不在 1～64 之内 | 拒绝 |
| 根描述符 | `Flags` | 1.1 版起有头文件之外的位 | 只写一行 |
| 静态采样器 | `ShaderVisibility` | 不在 0～7 之内 | 拒绝 |
| 全部参数 | 推常量占用 | 合计超过 64 个双字 | 拒绝 |
| 句柄 | `hDevice` | 为空 | 拒绝（创建） |
| 句柄 | `hRootSignature` | 为空 | 拒绝（创建与销毁） |

- 头文件之外的 `Flags` 位只写一行、不拒绝的原因：位由运行时定义，以后的头文件可能新增。当驱动提前拒绝时，运行时此后传入的根签名无法创建，问题会出现在与本项无关的地方。
- 两个直接索引标志（`CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` 0x400 与 `SAMPLER_HEAP_DIRECTLY_INDEXED` 0x800）由根签名记下，查询函数 `d3d12_root_signature_heap_indexing` 返回两个本头常量 `D3D12_RSIG_HEAP_INDEXED_VIEWS`（1）与 `_SAMPLERS`（2）的组合，供资源映射与根参数上传使用。建成行的标志字段名是 `Flags`（大写），`heap_indexing=<none|views|samplers|views+samplers>` 在 `private size` 之后、`live` 之前。
- 这两个标志与 `LOCAL_ROOT_SIGNATURE`（0x80）同用时拒绝：着色器模型 6.6 的动态资源不允许本地根签名带这两个标志 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md:100-101]，三个版本同样处理。原因行写出 `Flags` 的完整取值与命中的标志名，返回 `E_INVALIDARG`。与设备的绑定层级和着色器模型无关：运行时已核对标志与着色器的配套关系，驱动只在映射与上传两处按标志决定行为。规则见[绑定层级 3 与动态资源](../../sm6/binding-tier3/design.md)。
- 根参数个数与静态采样器个数的两个上限取自 D3D12 API 的常量：根签名最多占 64 个双字（`D3D12_MAX_ROOT_COST`）[SDK: um/d3d12.h:1063]；静态采样器最多 2032 个（`D3D12_MAX_LIVE_STATIC_SAMPLERS`）[SDK: um/d3d12.h:1056]。每个根参数至少占 1 个双字，因此 64 个双字的上限也把根参数个数限在 64 个以内。

## 创建与销毁

创建：

1. 核对设备句柄、根签名句柄与入参。
2. 用规划函数校验，并按声明次序累计每个参数的占用，累加范围个数，计算各段（带静态采样器时含内嵌堆存储）的大小与偏移。一张表的范围个数没有上限：DDI 头的 `D3D12DDI_ROOT_DESCRIPTOR_TABLE_0013` 只有个数与指针 [SDK: um/d3d12umddi.h:3700-3704]，vkd3d-proton 也只遍历 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:520]。范围个数乘以每个范围的字节数可能超出 32 位，分段按 64 位相加，总字节数放不进 `SIZE_T` 时回 `E_OUTOFMEMORY` 并写原因，求大小回 0。
   推常量起点在创建时按三段排列：根描述符（每个 2 个双字）、根常量（`Num32BitValues` 个双字）、描述符表（每张表 1 个双字），段内按声明次序。
3. 把私有内存按总字节数清零，写入头部。
4. 按参数次序复制布局；描述符表的范围连同换算后的表内起点一起复制。
5. 复制静态采样器。
6. 带静态采样器时建静态采样器集合（"静态采样器集合"一节）：内嵌 GPU 内存、逐个编码写入、经后端表建第 3 套外部集合；中途失败按相反次序收尾并返回。
7. 存活计数加一，写一行关键行；详细开关打开时每个参数再写一行，集合的建成行每次写。

销毁：带静态采样器时先经 `heap_set_destroy` 拆第 3 套集合，再解除映射并销毁内嵌 GPU 内存（建立的相反次序），然后存活计数减一，写一行关键行，集合的拆除行每次写。没有集合时只减计数。私有内存由运行时释放，驱动不改动对象本身的内容。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 布局存在根签名对象里，只算推常量的位置 | 一个根签名与一次管线创建之间不需要 Vulkan 的状态对象；接硬件资源表是后续工作 | 创建时就建 `VkPipelineLayout` | [SDK: um/d3d12umddi.h:12269]；[参考: src/panfrost/vulkan/panvk_vX_physical_device.c:830] |
| 求大小与创建共用一份规划函数 | 私有内存的大小由前者的返回值决定，两处各计算一遍会写到分配范围之外 | 各自遍历入参 | — |
| 变长数组用偏移与下标，不用指针 | 对象在私有内存里可以整体搬动；查询函数不依赖对象地址 | 段内放指针 | — |
| 三版参数结构按同一份处理，版本只影响 `Flags` | 三版的参数与静态采样器结构相同，取值差异只在两处 `Flags` | 按版本各留一份结构 | [SDK: um/d3d12umddi.h:12269] |
| 无界范围接受并记为无界 | 布局里无处安放它的个数，而拒绝会挡住合法的根签名 | 拒绝 | — |
| 头文件之外的 `Flags` 位只写一行 | 提前拒绝会让运行时此后传入的根签名无法创建 | 拒绝 | — |
| 静态采样器集合随根签名建拆，内嵌堆存储放在私有内存末段 | 集合的指针由命令列表按当前根签名取用，销毁即失效；私有内存由运行时按求大小的返回值分配，内嵌堆的存储放进去之后求大小与创建仍然共用同一份分段 | 集合建在设备级的去重池里（推常量末尾要加"池内起点"字，计算已定的布局两侧都要改）；内嵌堆单独分配对象 | [推断] |
| 静态采样器的表外取值不使根签名建不成；设备问题回 `E_FAIL`，内存失败回 `E_OUTOFMEMORY` | 采样器字段由运行时先校验，驱动拒绝只会使运行时移除设备；剩下的失败对应建立步骤，运行时按返回码区分内存不足与设备问题 | 编码不收时回 `E_INVALIDARG`（每发现一类运行时照收的取值就要放宽一次） | [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:8523-8560] |
| 集合的建成行与拆除行每次都写 | 命令列表一侧按根签名换用集合，绑定出错时要能从一轮日志对出根签名、集合与采样器个数 | 只在详细开关下写 | — |
| 静态采样器的拒绝行每次都写，字段与原值由编码函数经错误结构交回 | 一次拒绝就移除设备，各次拒绝的根签名不同；一行里同时有根签名、序号、寄存器、字段与原值，不必再找编码函数的另一行 | 编码函数与根签名各写一行、都只写第一次（同一进程里第二个被拒的根签名没有原因行） | 开发板实测 |
