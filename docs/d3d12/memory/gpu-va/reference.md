# GPU 地址的参考

上级：[GPU 地址](README.md)。裁剪的情形与地址堆的取值见 [design.md](design.md)。

## 纯函数

`d3d12_resource_clip_reserved_range` 在 `src/panfrost/d3d12/d3d12_resource_rules.h`（header-only，`static inline`），只依赖 `d3d12umddi.h` 的类型，不依赖 PanVK 与 kmod。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_resource_clip_reserved_range` | 请求范围的起点与长度、地址堆的起点与长度，输出 `struct d3d12_resource_va_range *` | 交集非空 1，空 0 | 返回落在堆内的一段；返回空时输出的起点与终点都是 0 |

`struct d3d12_resource_va_range` 有两个 `uint64_t` 字段 `start` 与 `end`，终点不含。

同一头文件里的 `d3d12_resource_gpu_va` 算缓冲的 GPU 地址（堆的地址加放置偏移），接口见 [缓冲资源的参考](../buffers/reference.md)。建堆的容纳判定用 `d3d12_heap_rules.h` 的 `d3d12_heap_fits_address_range`，接口见 [堆的参考](../heaps/reference.md)。

## 实现位置

| 入口 | 位置 | 用途 |
|---|---|---|
| `panvk_d3d12_internal_address_range` | mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c`，声明在 `panvk_d3d12.h` | 读逻辑设备地址堆的起点与长度；设备为空、输出为空或地址堆长度为 0 时返回假并写一行原因 |
| `panvk_d3d12_internal_address_reserve` | 同上 | 按地址堆裁剪请求范围，在主地址堆里占住裁后的一段，再把它移进预留池并登记进预留范围表；返回假表示这一段没占住（主地址堆里已分出去、裁后为空或扩表失败），原因写一行；D3D12 前端建设备时据此失败并回 `E_INVALIDARG`。预留池里的地址只给按给定 GPU 地址创建的堆与缓冲（能力 1087 报 `RecreateAtTier=1`），自选地址不从预留池取，见[抓帧与回放的驱动支持的设计](../../integration/capture-replay/design.md)的"两本账与预留范围" |
| 后端表的 `address_range` | mesa 的 `src/panfrost/d3d12/d3d12_device.h`，实现在 `d3d12_device_panvk.c` | 把上面第一个入口交给 D3D12 前端；建堆时 `d3d12_heap.c` 用它读区间 |

## 预留与取用的日志

| 日志行 | 含义 |
|---|---|
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: the device's GPU address heap is 0x… + 0x…, the range has no usable part inside it (the clipped range must be non-empty, its start must be non-zero, and the end must not wrap), the range stays unreserved` | 裁后为空或裁后起点为 0 |
| `panvk_d3d12: GPU address range StartAddress=0x… SizeInBytes=0x… clipped to 0x… + 0x…: the device's GPU address heap is 0x… + 0x…, the part outside the heap is not reserved` | 裁掉了一部分，只预留裁后的一段 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: the device's GPU address heap is 0x… + 0x… and the range is not free in it, the range stays unreserved` | 裁后的一段在地址堆里不空闲 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: no host memory to grow the reserved range table from capacity … to …, the range stays unreserved` | 预留范围表的容量扩不出内存 |
| `pfnCreateHeapAndResource: heap desc rejected: ByteSize=… rounds to …, Alignment=… gives the GPU address alignment …, the device's GPU address heap is 0x… + 0x…: the heap does not fit, hResource=… is not allocated, return E_OUTOFMEMORY (0x8007000e)` | 堆放不进地址堆 |
| `pfnCreateHeapAndResource: create at GPU VA 0x<16 位> size 0x<16 位> (<heap\|placed buffer>), hRTHeap=<句柄>, hResource=<句柄>` | 资源描述带非 0 的 `CreateAtVirtualAddress`，且资源类型是缓冲：堆或放置缓冲按这个地址创建。每个带地址的调用一行，不属于拒绝 |
| `pfnCreateHeapAndResource: heap desc rejected: CreateAtVirtualAddress=0x<16 位> size 0x<16 位> is outside the device's GPU address heap 0x<16 位> + 0x<16 位>; …, return E_INVALIDARG (0x80070057)` | 给定地址加大小回绕、在地址堆之前或末尾越过地址堆 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: <原因>` | 按给定地址取址失败。原因四种：`the range is not free in the reserve pool`、`the range crosses the edge of a reserved range`、`the range is not free in the GPU address heap 0x… + 0x…`、`the device's VM picks GPU addresses itself, so the given address cannot be reserved` |

以上各行除 `create at GPU VA` 一行之外，同一原因只写第一次，之后只计数。按给定地址创建的全部日志行见[抓帧与回放的驱动支持的参考](../../integration/capture-replay/reference.md)的"日志行"。

## 返回空的语义

| 输入 | 返回 |
|---|---|
| 请求长度 0 | 空 |
| 地址堆长度 0 | 空 |
| 请求范围或地址堆的终点跨过 `2^64` | 空 |
| 请求范围与地址堆没有交集，或只贴住起点、终点 | 空 |

## 开发板实测的取值

| 名称 | 值 |
|---|---|
| 整窗 | `[0x100000000, 0x200000000)` |
| 地址堆 | `[0x102000000, 0x200000000)` |
| 地址堆的长度 | `0xFE000000` |
| 第一次解除映射的地址与长度 | `0x1FF400000`，2560 页（16 MiB） |
