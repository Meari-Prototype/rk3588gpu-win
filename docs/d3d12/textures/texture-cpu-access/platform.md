# CPU 访问纹理的运行时规则

上级：[CPU 访问纹理](README.md)。本驱动一侧的规则见 [design.md](design.md)，接口见 [reference.md](reference.md)。

本文件写 D3D12 运行时对"由 CPU 读写纹理"的规定与做法：哪些堆、哪些接口、运行时向驱动要哪些信息，以及开发板上运行时实际查询到的能力。运行时的行为取自 WDK 头文件的注释与公开 API 的原型；没有开发板实测的部分标注 `[推断]`。

## 能由 CPU 读写的内存

运行时允许应用在两类内存上建纹理：

| 堆 | `CPUPageProperty` | 用法 |
|---|---|---|
| 上传堆与回读堆 | `WRITE_COMBINE`、`WRITE_BACK` | 提交纹理建在隐式堆（`D3D12_HEAP_TYPE_UPLOAD` 与 `D3D12_HEAP_TYPE_READBACK`）上；上传堆只能写、回读堆只能读 |
| 自定义堆 | `WRITE_COMBINE` 或 `WRITE_BACK` | 放置纹理建在应用给的堆上，读写方向不限 |

`CPUPageProperty` 为 `NOT_AVAILABLE` 的堆不能由 CPU 访问。本驱动按堆描述的同名字段判（[参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_heap_rules.h:168-175]）；CPU 可见的堆在分配私有数据里不置 `NO_CPU_VISIBLE` 位，内存对象按 `DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT` 建（[堆的设计](../../memory/heaps/design.md) 的"内存对象的属性位"）。

## 读写的接口

- 缓冲用 `Map` 与 `Unmap`，整块内存按地址读写（[参考: SDK um/d3d12.h] 的 `ID3D12Resource::Map`）。本驱动不在 CPU 访问纹理的路径上，缓冲的映射归[堆](../../memory/heaps/README.md)。
- 纹理用 `ID3D12Resource::WriteToSubresource` 与 `ReadFromSubresource`：调用方给子资源下标、目标区域与源数据的行距与片距 [参考: SDK um/d3d12.h:4874-4880]。运行时不要求应用按纹理的布局连续存放，只在行距与片距之内按行拷贝。
- 运行时要计算每一次拷贝在纹理里的地址，因此向驱动查询一个子资源的偏移、行距与片距（`pfnCheckSubresourceInfo`，入参是资源与子资源下标，输出是一个 `D3D12DDI_SUBRESOURCE_INFO`）[SDK: um/d3d12umddi.h:1836-1840]。本驱动的回答见 [reference.md](reference.md) 的"子资源信息"。
- `WriteToSubresource` 与 `ReadFromSubresource` 的规则是"资源在 CPU 可见的堆上、子资源在资源的范围内、拷贝不跨出子资源"；运行时先把不满足的调用拒掉 [推断]，驱动一侧只需回答布局。

## 运行时调到的入口

开发板实测（`tex_cpu`：自定义 L0 堆，`CPUPageProperty` 为 2 与 1，256×256 的 `R8G8B8A8_UNORM`，`Flags=0x10`，放在偏移 0）：

1. 建纹理之前，运行时对纹理描述调两次 `pfnCheckResourceAllocationInfo`（`AlignmentRestriction=65536`），再照大小建堆、放纹理。
2. 每次 `WriteToSubresource` 与每次 `ReadFromSubresource` 各调一次 `pfnMapHeap` 与一次 `pfnCheckSubresourceInfo`（子资源 0）；`tex_cpu` 每种页属性的一遍里写一次、读一次，`pfnMapHeap` 共调两次。全程 82 行 `pfnMapHeap` 都是 `map count 1`。
3. 驱动的拷贝入口没有调到，读写由运行时在映射指针上用 CPU 完成。解除映射成功时驱动不写日志行，日志里看不到 `pfnUnmapHeap`；每次映射都是 `map count 1`，说明两次调用之间映射计数回到 0，即运行时在每次调用之后调过 `pfnUnmapHeap` [推断]。

## 运行时怎样换算地址

- 子资源信息 `D3D12DDI_SUBRESOURCE_INFO` 除偏移、行距、片距之外还有三个"交错前偏移"（`RowBytePreSwizzleOffset`、`ColumnPreSwizzleOffset`、`DepthPreSwizzleOffset`）[SDK: um/d3d12umddi.h:603-611]；分配信息 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022` 有 `Layout` 与两组交错转换 [SDK: um/d3d12umddi.h:4769-4780]；交错图案的取值有行主序（`D3D12DDI_SP_ROW_MAJOR`）、64KB 标准交错与设备相关交错 [SDK: um/d3d12umddi.h:199-204]。运行时据此按"纹理的布局对应的交错图案 + 子资源信息的偏移与行距"换算每个字节的地址 [推断]。
- 纹理的布局取自分配信息的 `Layout`：运行时只对纹理描述调了分配信息查询，没有别的入口告诉它布局 [推断]。
- 布局是 `UNDEFINED` 时运行时没有交错图案可用，两个调用照样返回 `S_OK`，读写的却不是驱动交代的地址。开发板实测：驱动回答 `Layout=0`、子资源信息"偏移 0、行距 1024、片距 262144"时，探针写入的图样（每行 `(行 × 1024 + 列) & 0xff`，每 256 字节里 0 到 255 各出现一次）读回 262144 字节中 261120 字节不同。恰好 1024 字节相等，说明每 256 字节内读回为常量，最可能是整块同一个常量 [推断]。算术依据：任何一个常量值在每 256 字节里恰好与图样相等一次，256 行 × 每行 4 次 = 1024 个字节相等，不论常量是几都得到 261120；行距或起始偏移差一处时，相等的字节数不会恰好是 1024 [推断]。
- 本驱动对仅线性查询成功的颜色描述回答 `Layout=ROW_MAJOR`，不论形状（[design.md](design.md) 的"分配信息的布局"），运行时按行主序图案与子资源信息的行距逐行拷贝，与线性布局相同 [推断]。
- 多子资源纹理：`WriteToSubresource` 与 `ReadFromSubresource` 的入参是一个子资源下标，运行时为每次调用查一次这个子资源的子资源信息（二维单子资源纹理上开发板实测每次调用查一次），按"子资源偏移 + 片 × 片距 + 行 × 行距 + 列字节"换算地址 [推断]。依据：交错图案是按子资源定义的——分配信息另有逐级 mip 的交错转换 `MipLevelSwizzleTransition` [SDK: um/d3d12umddi.h:4769-4780]，子资源信息带三个交错前偏移，说明运行时对每个子资源单独套用图案；行主序图案没有交错，三个交错前偏移是 0。开发板上 `tex_cpu_shapes` 的 `mismatch` 与每个子资源的 `CPU view` 诊断行核对这一条。这一条在开发板上的结果由 `tex_cpu` 的 `mismatch` 与详细日志的诊断行核对（[testing.md](testing.md) 的"开发板上的检查"）。
- 运行时只在纹理放在 CPU 可见堆上时调这两个函数；分配信息查询不带堆的属性，运行时为放在不可映射堆上的同一描述得到的也是这一回答，但不会用它做 CPU 读写 [推断]。

## 布局的限制

- 深度模板纹理不能由 CPU 读写：D3D12 的可映射堆上不建深度模板纹理（[design.md](design.md) 的"CPU 可见堆上的深度模板纹理与多重采样纹理"），运行时在自定义的可映射堆上建深度模板纹理时驱动的回答是 `E_NOTIMPL`，vkd3d-proton 对同一情形同样不支持。公开 API 不把这一条写成拒绝的判据，运行时应先拒 [推断]。
- 行主序纹理只用于跨适配器共享：D3D12 的规则把 `ROW_MAJOR` 限制在二维、1 级 mip、1 层、单采样，并要求 `ALLOW_CROSS_ADAPTER` 标志 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3489-3517]。本驱动收 `ROW_MAJOR` 的二维单子资源描述，但跨适配器标志在校验处拒绝（[纹理资源的校验](../texture-resources/design.md) 的"校验"），因此运行时的跨适配器路径到不了本驱动；`ROW_MAJOR` 的普通描述仍按线性建（[design.md](design.md) 的"行主序描述"）。
- 行距与片距由运行时按 1003 的回答算：`PitchAlignment` 与 `DepthPitchAlignment` 是行距与片距的对齐，`MaxElementSize` 是元素字节的上限 [推断]。本驱动报 `16/64/64/64` 与 `NONE` 标志，于是运行时给出的行距与片距与 PanVK 的缺省线性布局相同。

## 开发板实测

- 1003 在建设备时查询一次，`DataSize=20` 为开发板实测；`pInfo` 没有记进日志，布局位与功能单元按日志里没有非法取值行推定为 {`D3D12DDI_TL_ROW_MAJOR`, 0} [推断]；回答 `subcaps=0 flags=0`（[能力回答的平台记录](../../loading/caps/platform.md) 的第 18 行）。这次回答改成本文件的四项取值之后，开发板上应记录新的子能力；`DataSize=20` 是这一类的唯一一版结构。
- 1000 与 1060 在开发板上一次也没有被查询（[能力回答的平台记录](../../loading/caps/platform.md) 的"没有查询的类型"）。它们的回答只在电脑上的单测里核对。
- `tex_cpu` 子测试在 UMA 设备上建 256×256 的二维纹理、写递增图样再读回。运行时调到的入口与读回结果见上面两节。
- 分配信息回答 327680 字节（三种放置方式取最大，AFBC 那一种），放在 CPU 可见堆上按线性建、用 262144 字节；大小不同是分配信息的规则（[纹理布局的设计](../layouts/design.md) 的"对齐与分配信息"），不影响读写。
- 两种页属性的堆都映射成写合并（`pfnMapHeap` 的说明行）；读写结果与页属性无关。
- 1003 的实收值只有 `DataSize=20`，`pInfo` 的二元组是推定的。
