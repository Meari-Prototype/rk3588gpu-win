# 采样器的参考

上级：[采样器](README.md)。规则、表外取值的换算与编码字段见 [design.md](design.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `pfnCreateSampler` | D3D12 运行时 | 入：设备句柄、`D3D12DDIARG_CREATE_SAMPLER_0096 *`、目的 `D3D12DDI_CPU_DESCRIPTOR_HANDLE`。无返回值 | 实现在 `src/panfrost/d3d12/d3d12_sampler.c` 的 `d3d12_sampler_create`，由 `d3d12_descriptor_area.c` 装进设备核心表 |
| `d3d12_static_sampler_encode` | 本驱动（根签名建立时调用） | 入：设备对象、`D3D12DDI_STATIC_SAMPLER_0100 *` 的副本、32 字节输出。编码完成回 true；描述或输出为空、设备没有按架构的函数表时回 false | 只做编码，不放置。表外字段换成缺省值并写原因行，失败时同样自己写原因行 |

- `pfnCreateSampler` 的原型是 `D3D12DDI_CREATE_SAMPLER_0096`，参数包装是 `D3D12DDIARG_CREATE_SAMPLER_0096`，里面只有一个 `pSamplerDesc`（[SDK: um/d3d12umddi.h:11704-11709]）。设备核心表 0109 版的这一项就是 `_0096` 原型（[SDK: um/d3d12umddi.h:13515-13520]）。
- 两张采样器描述的字段与表外取值的换算见 [design.md](design.md)的"规则"。
- 静态采样器的副本由根签名保存，取用接口是 `d3d12_root_signature_static_sampler`（[根签名的参考](../../binding/root-signature/reference.md)）。根签名把编码结果写进第 3 套集合的内嵌 GPU 内存。

## 记录

目的句柄必须在采样器堆里（`D3D12DDI_DESCRIPTOR_HEAP_TYPE_SAMPLER`）。一条记录 64 字节，布局见[描述符堆的记录](../../binding/descriptor-heaps/design.md)的"记录"与"采样器的记录"：

| 字节 | 内容 |
|---|---|
| 0～31 | 32 字节硬件描述（按架构编出的 Sampler） |
| 32～55 | 保留区，写 0 |
| 56～63 | 所属描述符堆对象的地址，建堆时写入 |

- 写入经 `d3d12_descriptor_write`。着色器可见的采样器堆随后把第 0～31 字节复制到 GPU 一侧的第 `index` 个 32 字节；GPU 一侧的第二段（保留 N × 32）不写，保持建堆时的 0。CPU 侧堆没有 GPU 内存，只写记录。
- 采样器描述为空或设备没有按架构的函数表时写 56 字节全零的空描述；目的句柄不在采样器堆里时一个字节都不写。表外取值不写空描述，按缺省值写入。空描述与合法记录一样经 `d3d12_descriptor_write` 更新两份副本。
- 描述符拷贝复制记录的 0～55 字节，56～63 字节写成目的堆的地址（[描述符拷贝](../../binding/descriptor-copy/README.md)）。采样器堆的 16 字节视图参数不参与取样，拷贝仍然复制，两处都是 0。

## 静态采样器编码

`d3d12_static_sampler_encode` 的输入是 `D3D12DDI_STATIC_SAMPLER_0100`；`ShaderRegister`、`RegisterSpace` 与 `ShaderVisibility` 不参与编码，只写进详细行。输出是一条 32 字节硬件描述，字段与动态采样器完全相同（[design.md](design.md)的"编码"）。

- 编码完成时回 true，输出被编码结果覆盖。表外字段（含边框色不在五个枚举值内）换成缺省值，每个字段写一行原因，编码仍然完成。
- 描述为空、设备为空、设备没有按架构的函数表、输出为空时回 false；输出非空时写成 32 字节全零。每种失败写一行原因（下表 `d3d12_static_sampler_encode:` 开头的三行），同一原因只写第一次。
- 根签名在建静态采样器集合之前先核对设备有按架构的函数表，静态采样器因此不会使根签名建不成（[根签名的设计](../../binding/root-signature/design.md)的"静态采样器集合"）。
- 调用方不得在编码之后再改输出：它是硬件描述符的完整副本，可以原样写进着色器可读的位置。

## 日志行

关键行立即写盘。采样器写入与静态采样器编码的成功行只在详细开关（`RK_D3D12_VERBOSE`）打开时写；表外取值行与失败行写出对象、字段与取值，同一原因只写第一次，之后只计数。

| 日志行（原文的格式） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateSampler: descriptor heap <地址> index <下标>: sampler record written: filter 0x<取值> (min <0\|1>, mag <0\|1>, mip <0\|1>), reduction <0～3>, compare <0\|1> (func <0～7>), address U/V/W <0～4>/<0～4>/<0～4>, max anisotropy <1～16> (MaxAnisotropy <原值>), LOD bias <值>, LOD <值>..<值>, flags 0x<取值>, border color <uint 四个整数\|float 四个浮点>` | 采样器已写进记录。`max anisotropy` 是生效值，括号里是描述的原值 | 详细开关打开时，每次成功写入 |
| `pfnCreateSampler: descriptor heap <地址> index <下标>: sampler record written empty` | 空描述已写进记录 | 详细开关打开时，每次写空 |
| `pfnCreateSampler: hDevice is NULL, the sampler record is not written` | 设备句柄为空 | 每次调用，只写第一次 |
| `pfnCreateSampler: desc is NULL, DestDescriptor.ptr=<地址>, the sampler record is not written` | 描述包装为空 | 同上 |
| `pfnCreateSampler: DestDescriptor.ptr=0, the sampler record is not written` | 目的句柄为 0 | 同上 |
| `pfnCreateSampler: DestDescriptor.ptr=<地址> is not in a SAMPLER heap, the sampler record is not written` | 目的句柄不在采样器堆里 | 同上 |
| `pfnCreateSampler: descriptor heap <地址> index <下标>: <字段>=<原值> (0x<原值>) <原因>` | 表外取值换成了缺省值（过滤、寻址、比较函数、标志），记录仍然写入 | 同一字段只写第一次 |
| `pfnCreateSampler: descriptor heap <地址> index <下标>: pSamplerDesc is NULL, the sampler record is written empty` | 采样器描述为空 | 只写第一次，之后写成空描述 |
| `pfnCreateSampler: descriptor heap <地址> index <下标>: the device has no per-arch function table with pack_sampler, the sampler record is written empty` | 设备没有按架构的函数表 | 同上，之后写成空描述 |
| `d3d12_static_sampler_encode: static sampler register <寄存器> space <空间>: 32-byte descriptor written: filter 0x<取值>, address U/V/W <0～4>/<0～4>/<0～4>, max anisotropy <1～16> (MaxAnisotropy <原值>)` | 静态采样器已编码。`max anisotropy` 是生效值，括号里是描述的原值 | 详细开关打开时，每次成功编码 |
| `d3d12_static_sampler_encode: static sampler register <寄存器> space <空间>: <字段>=<原值> (0x<原值>) <原因>` | 表外取值换成了缺省值（过滤、寻址、比较函数、标志、静态边框色），编码仍然完成 | 同一字段只写第一次 |
| `d3d12_static_sampler_encode: out is NULL, the static sampler descriptor is not written` | 输出为空 | 只写第一次 |
| `d3d12_static_sampler_encode: static sampler desc is NULL, the descriptor is written empty` | 描述为空 | 只写第一次，之后写空 |
| `d3d12_static_sampler_encode: static sampler register <寄存器> space <空间>: device <地址> has no per-arch function table with pack_sampler, the descriptor is written empty` | 设备为空或没有按架构的函数表 | 只写第一次，之后写空 |

- `d3d12_descriptor_write` 自身的失败（堆没建出、下标越界、负载为空）由描述符堆模块写原因，行首是 `d3d12_descriptor_write`；采样器入口不重复写。
- 表外取值行的原因短语由规则头的 `d3d12_sampler_fixup_field` 给出，是英文，写明所用的缺省值：`is not a D3D12 filter value, decoded by its bit fields with undefined filter types as point`、`is not a texture address mode, WRAP is used`、`is not in 1..8 with a comparison filter, NEVER is used`、`has unknown bits, they are ignored`、`is not a static border color, TRANSPARENT_BLACK is used`；字段名是 `Filter`、`AddressU`、`AddressV`、`AddressW`、`ComparisonFunc`、`Flags`、`BorderColor`。`ComparisonFunc` 只在过滤带比较时读（[design.md](design.md)的"比较函数与归约"）；`MaxAnisotropy` 只钳制、不写原因（[design.md](design.md)的"各向异性"）。

## 失败与次序

- 入口的次序固定：设备、描述、目的句柄、所属堆、换算、编码、写入。前四项失败时不改记录；采样器描述为空与没有函数表时写空描述；写入失败由写入函数写原因。
- 静态采样器的次序固定：输出、换算、函数表、编码。输出为空时不写；其余失败都写空。
- 写空的记录与合法记录一样更新着色器可见堆的 GPU 一侧；因此写空之后 GPU 一侧对应的 32 字节也是 0，不残留上一次的描述。
