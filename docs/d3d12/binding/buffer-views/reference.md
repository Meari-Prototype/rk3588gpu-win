# 缓冲视图的参考

上级：[缓冲视图](README.md)。取值见 [design.md](design.md)。

## 设备核心表项

descriptors 区在 `d3d12_descriptor_area.c` 里装上下面三项。原型没有返回值 [SDK: um/d3d12umddi.h:1885-1896]。

| 表项（`D3D12DDI_DEVICE_FUNCS_CORE_0109`） | 描述 |
|---|---|
| `pfnCreateConstantBufferView` | `D3D12DDI_CONSTANT_BUFFER_VIEW_DESC`：`BufferLocation`、`SizeInBytes`、`Padding` |
| `pfnCreateShaderResourceView` | `D3D12DDIARG_CREATE_SHADER_RESOURCE_VIEW_0002`：资源、格式、维度、`Shader4ComponentMapping`，缓冲一支是 `FirstElement`、`NumElements`、`StructureByteStride`、`Flags` |
| `pfnCreateUnorderedAccessView` | `D3D12DDIARG_CREATE_UNORDERED_ACCESS_VIEW_0002`：资源、格式、维度，缓冲一支另有 `hDrvCounterResource` 与 `CounterOffsetInBytes` |

三个入口都不调用 `pfnSetErrorCb`。描述指针、设备句柄或目的句柄不能用来定位一条 CBV/SRV/UAV 记录时，只写原因，目的记录保持原样。其余拒绝把那一条写成空描述符。

`Shader4ComponentMapping` 的缺省值是 `0x1688`。`D3D12DDI_BUFFER_SRV_FLAG_RAW` 与 `D3D12DDI_BUFFER_UAV_FLAG_RAW` 的值都是 1。

## 日志行

拒绝是关键行。同一原因仅写第一次，之后计数。分量映射的说明按设备对象各写一次，不拒绝视图。

| 触发 | 日志行里能看到的字段 |
|---|---|
| 设备句柄为空 | `hDevice is NULL` |
| 描述指针为空 | `desc is NULL` 与 `DestDescriptor.ptr` |
| 目的句柄为 0 | `DestDescriptor.ptr=0` |
| 目的不在 CBV/SRV/UAV 堆 | `DestDescriptor.ptr` 与 `is not in a CBV_SRV_UAV heap` |
| CBV 地址不是 256 的倍数 | `BufferLocation` 与 `is not a multiple of 256` |
| CBV 字节数为 0 | `SizeInBytes=0` |
| CBV 字节数不是 256 的倍数 | `SizeInBytes` 与 `is not a multiple of 256` |
| CBV 字节数大于 65536 | `SizeInBytes` 与 `exceeds 65536` |
| 纹理维度上资源不是纹理 | `ResourceType`、`ResourceDimension` 与 `is not a texture` |
| 纹理维度上资源没有建成 | `resource` 与 `is not a created texture` |
| 纹理视图的规则拒绝 | 第一个不合格字段的名、原值、原因短语（见[纹理视图的设计](../../textures/texture-views/design.md)的"校验"） |
| UAV 的维度是加速结构 | `ResourceDimension` 与 `is an acceleration structure` |
| 加速结构 SRV 的地址不是 256 的倍数 | `RaytracingAccelerationStructure.Location` 与 `is not 256-byte aligned` |
| 维度不是缓冲、纹理或加速结构 | `ResourceDimension` 与 `is not BUFFER (1)` |
| 资源没有建成 | `resource` 与 `is not a created buffer` |
| 资源不是缓冲 | `ResourceType` 与 `is not BUFFER` |
| `Flags` 含 RAW 以外的位 | `flags 0x…` 与 `has bits other than RAW` |
| RAW 的格式或步长不符合 | `format`、`stride`、`flags` 与 `is not a raw buffer view` |
| 步长非 0 但格式不是 `UNKNOWN` | `format`、`stride` 与 `is not a structured buffer view` |
| 格式、步长与 `Flags` 都对不上原始或结构化 | `is not a raw or structured buffer view` |
| 元素范围越过 `Width`，或乘法溢出，或字节数超过 32 位 | `width`、`FirstElement`、`NumElements`、`element`，以及 `exceeds the resource`、`overflows` 或 `does not fit in a 32-bit buffer descriptor` |
| 类型化格式不能作为 texel 缓冲 | `format`、`pipe`、`element` 与 `is not a supported typed buffer format` |
| 没有 `pack_texel_buffer` | `has no texel buffer descriptor encoder` |
| 计数器资源没有建成 | `counter` 与 `is not a created buffer` |
| 计数器资源不是缓冲 | `counter`、`ResourceType` 与 `is not BUFFER` |
| 计数器偏移不是 4096 的倍数 | `CounterOffsetInBytes` 与 `is not a multiple of 4096` |
| 计数器偏移加 4 越过资源 | `CounterOffsetInBytes`、`width` 与 `exceeds the counter resource` |
| 计数器地址溢出 | `CounterOffsetInBytes` 与 `overflows the counter address` |
| 函数表没有 `pack_buffer` | `has no buffer descriptor encoder` |
| 分量映射不是 `0x1688` | `device` 与 `Shader4ComponentMapping=0x… is not 0x1688, ignored` |
| 视图参数放不下 16 位元素字节数或 32 位首元素 | `element bytes`、`FirstElement` 与 `does not fit in the 16-bit element length and the 32-bit first element of the view parameters` |

空视图（资源句柄为空且维度是缓冲）与地址为 0 的 CBV 不写原因，也不留视图参数：这一份写成六项全 0。计数器偏移合法时也不写原因。拒绝行在已经定位到堆时带堆地址与下标。目的句柄不能定位一条记录时，行里是句柄，没有堆地址。
