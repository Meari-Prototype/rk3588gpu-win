# 标准分配的接口

## DDI 契约

```
NTSTATUS DxgkDdiGetStandardAllocationDriverData(hAdapter, pGetStandardAllocationDriverData)
```

- 首参是适配器，第二个参数是 `DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA` `[SDK: d3dkmddi.h:4191-4200]`。
- PASSIVE。只读入参，不建对象、不拿锁。
- `pGetStandardAllocationDriverData` 为空，或联合体指针 `pCreateStagingSurfaceData` 为空，回 `STATUS_INVALID_PARAMETER`。四个类型的指针在联合体里同址。

## 输入

| 类型 | 输入字段 |
|---|---|
| 1 `SHAREDPRIMARYSURFACE` | `Width`、`Height`、`Format`、`RefreshRate`（记成私有数据的分子与分母两个字段） |
| 2 `SHADOWSURFACE` | `Width`、`Height`、`Format` |
| 3 `STAGINGSURFACE` | `Width`、`Height`。格式不使用入参 |
| 4 `GDISURFACE` | `Width`、`Height`、`Format`、`Type`（GDI 子类型）。子类型 7、8 格式 `UNKNOWN` 时 `Width` 是字节数、`Height` 是 1 |
| 1～4 以外的值（含 0） | 无；回 `STATUS_NOT_SUPPORTED` |

## 输出

| 字段 | 值 |
|---|---|
| `AllocationPrivateDriverDataSize` | 88 |
| `pAllocationPrivateDriverData` | 非空时写入 88 B 的 `RKG_STD_ALLOC_PRIV`；为空时只回大小；缓冲小于 88 B 时回 `STATUS_INVALID_PARAMETER`，不写缓冲、不改两个大小 |
| `ResourcePrivateDriverDataSize` | 0 |
| 类型 2、3、4 的 `Pitch` | 第二趟（缓冲非空且够 88 B）写计算出的字节行距；第一趟与缓冲过小时不改 |
| 类型 1 的 `RefreshRate` | 从入参抄进私有数据，`DescribeAllocation` 时回给 dxgkrnl |

- 第二趟的 `AllocationPrivateDriverDataSize` 同时是入参：系统把第一趟回的大小填回这一格，驱动按它核对缓冲够不够。

## 私有数据布局

`RKG_STD_ALLOC_PRIV` 共 88 B。

| 顺序 | 字段 | 内容 |
|---|---|---|
| 0..47 | `Priv2` | `RKG_ALLOC_PRIV2`，见[分配级私有数据](../allocations/reference.md#分配级私有数据) |
| 48 | `StdMagic` | `'RKGS'` = `0x53474B52` |
| 52 | `StdType` | `D3DKMDT_STANDARDALLOCATION_TYPE` |
| 56、60 | `Width`、`Height` | 像素；跨适配器堆的 `Width` 是字节数 |
| 64 | `Format` | `D3DDDIFORMAT` |
| 68 | `Pitch` | 字节行距 |
| 72 | `GdiType` | `D3DKMDT_GDISURFACETYPE`，类型 4 才有 |
| 76、80 | `RefreshNumerator`、`RefreshDenominator` | `D3DDDI_RATIONAL` 的分子与分母，类型 1 才有 |
| 84 | `Reserved` | 0 |

- `Priv2.Size = 行距 × 高`（跨适配器表面另按 4 行对齐），`Priv2.Alignment = 0`，`Priv2.Flags = 0`（跨适配器堆为 `F_UNCACHED`）。
- 定义在 `driver/stdalloc.h`，字段全是 `uint32_t`；`StdMagic`、`GdiType` 的偏移与总大小 88 B 由编译期断言守住。D3D12 用户态驱动包含同一份头文件读这份数据。

## 格式与每像素字节

| 每像素字节 | `D3DDDIFORMAT` |
|---|---|
| 4 | A8R8G8B8、X8R8G8B8、A8B8G8R8、X8B8G8R8、A2R10G10B10、A2B10G10R10 |
| 2 | R5G6B5、X1R5G5B5、A1R5G5B5 |
| 1 | P8、L8、A8 |
| 8 | A16B16G16R16F |
| 其他 | 回 0，调用者按 `STATUS_INVALID_PARAMETER` 拒绝 |

- `A16B16G16R16`（UNORM）与 `A32B32G32R32F` 不在本表内，标准分配用不了。共享表面的转换表认得它们。

## 返回码

| 返回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 类型 1～4，宽高与格式合格；GDI 子类型 7、8 格式 `UNKNOWN`、高 1、宽为非 0 的 4 KiB 整数倍 |
| `STATUS_INVALID_PARAMETER` | 参数为空；宽或高为 0、超过 16384；格式不在表内；跨适配器堆的高不是 1 或宽不是非 0 的 4 KiB 整数倍；第二趟的缓冲小于 88 B |
| `STATUS_NOT_SUPPORTED` | 类型 1～4 以外的值（含 0）；GDI 子类型 `EXISTINGSYSMEM` |

- 没有 `STATUS_NO_MEMORY`：本函数不分配内存。

## 日志

`ddi.c` 的包装按类型打印入参与结果。

```
ddi: GetStandardAllocationDriverData #%ld type %u %ux%u fmt %u gdi type %u -> 0x%08x: pitch %u alloc priv %u (buffer %p) resource priv %u
```

| 字段 | 含义 |
|---|---|
| `#%ld` | 本类调用序号；前 16 次逐条，之后每 256 次一条 |
| `type`、`%ux%u`、`fmt`、`gdi type` | 入参的类型、宽高、格式与 GDI 子类型；暂存表面的 `fmt` 记 0 |
| `0x%08x` | 返回码。成功记 `I`，失败记 `W` |
| `pitch` | 类型 2、3、4 的行距出参；类型 1 为 0 |
| `alloc priv`、`(buffer %p)` | 私有数据大小与调用者给的缓冲。只问大小时缓冲为 `NULL`，`alloc priv` 为 88 |
| `resource priv` | 恒 0 |

- 失败时另有一条 `W ddi: <DDI 名> -> 0x%08x`。

`alloc.c` 的拒绝行写出原因：

```
W std alloc query on adapter %p rejected (<size query|data query>): type %u %ux%u fmt %u gdi type %u: <字段> = %llu: <原因>; returns <STATUS_NOT_SUPPORTED|STATUS_INVALID_PARAMETER>; later rejections of this reason are only counted
D std alloc query rejected %ld times for <字段> = %llu: <原因>
```

- 每种原因只在第一次写 `W` 行；之后只计数，这一原因每满 64 次写一行 `D` 累计，行中的字段与取值是这一次的。几种原因交替出现时，各自仍只写第一次。
- 原因记在 16 项的固定表里（`RkgStdPlan` 的 7 种，加上第二趟缓冲过小 1 种，共 8 种）；表满时新的原因只计数，不写行。
- 字段名：`StandardAllocationType`、`pCreateGdiSurfaceData->Type`、`pCreateGdiSurfaceData->Width`、`pCreateGdiSurfaceData->Height`（跨适配器堆）、`Width`、`Height`、`Format`、`AllocationPrivateDriverDataSize`（第二趟缓冲过小）。

`CreateAllocation` 收到带 `'RKGS'` 而与本驱动会写出的数据不相同的私有数据时拒绝（`STATUS_INVALID_PARAMETER`），写出原因：

```
W alloc: create %u/%u rejected: private data carries the standard allocation magic but <字段> = %llu: <原因> (type %u %ux%u fmt %u gdi type %u pitch %u, priv size %llx flags %x, pid %p); STATUS_INVALID_PARAMETER, later refusals of this reason are only counted
D alloc: standard allocation private data rejected %ld times (last: <原因>)
```

- 原因与上一次写全行的原因不同才写 `W` 行；相同时只计数，每满 64 次写一行 `D`。
- 字段名：查询的那几个字段名之外，另有 `Pitch`、`Priv2.Size`、`Priv2.Base.Flags`。

跨适配器分配建成时，`CreateAllocation` 在 `std alloc … created` 之后另写一行：

```
I std alloc %p (#%ld): cross-adapter gdi type %u[ heap (existing system memory, format UNKNOWN)]: flags2 %x (cpuvis %u cached %u permanent-sysmem %u) priv flags %x (gpu <uncached|cached>) set %x
```

## 开关

- 本模块没有注册表开关。
