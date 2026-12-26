# 显存与地址映射的参考

本文件列内存堆与内存类型、BO 标志到分配标志的折算、两类诊断日志的格式与字段、支持的外部内存句柄与格式。

## 内存堆与内存类型

| 项 | Windows 上的取值 |
|---|---|
| 堆的数量 | 一个 |
| 堆的标志 | `DEVICE_LOCAL` |
| 堆的大小 | 按系统物理内存折算：不超过 4 GiB 取一半，超过取 3/4。系统内存用 Mesa 的 `os_get_total_physical_memory` 读取，不用 `sysinfo()`。折算规则同上游 |
| 内存类型 | 两个：下标 0 `DEVICE_LOCAL`（0x1）；下标 1 `DEVICE_LOCAL\|HOST_VISIBLE\|HOST_COHERENT`（0x7）。没有带 `HOST_CACHED` 的类型 |

内存类型表由上游 `panvk_physical_device.c` 按后端的 `is_io_coherent` 与 `supported_bo_flags` 生成，本项目不改这张表：

- `is_io_coherent`：后端照上游 panthor 后端按内核报的 `selected_coherency` 取。RK3588 的 GPU 不是 IO 一致（设备树 `gpu` 节点没有 `dma-coherent`，开发板实测 `GPU_COHERENCY_PROTOCOL` 为 31，即 NONE），后端报假，上游因此不生成"`HOST_CACHED` 且 `HOST_COHERENT`"的类型。依据见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md) 第 2 节。
- `WB_MMAP` 不上报进 `supported_bo_flags`：`Lock2` 的 CPU 映射恒为写合并，用户态要不到写回映射。上游因此不生成要求真 CPU 缓存维护的"`HOST_CACHED` 但不 `HOST_COHERENT`"类型。
- 剩下的主机可见类型与写合并映射相符，CPU 写入不需要缓存维护。`vkFlushMappedMemoryRanges` 与 `vkInvalidateMappedMemoryRanges` 照上游实现，对这些 BO 不排队任何操作，与上游在同样配置下的行为相同。
- 设备 IO 一致时（上游语义），上游另在下标 1 生成 `DEVICE_LOCAL\|HOST_VISIBLE\|HOST_CACHED\|HOST_COHERENT`（0xf），原下标 1 的类型移到下标 2。外部内存导入的判定对两种类型表都成立，见 `panvk_ext_mem_win32.h` 的 `panvk_ext_mem_win32_import_type_ok`。

## BO 标志到分配标志

| BO 标志 | 分配标志 | 说明 |
|---|---|---|
| `NO_MMAP` | `F_NO_CPU_VISIBLE` | 用户态不会调 `Lock2` |
| `GPU_UNCACHED` | 按未缓存映射 | 与 CPU 映射属性独立 |
| `WB_MMAP` | 忽略 | 缺省 CPU 映射就是写合并，`supported_bo_flags` 也没上报这一位 |
| `ALLOC_ON_FAULT` | — | 不支持，直接拒绝 |

## 分配失败的诊断行

建分配、取地址、GPU 映射、CPU 映射任一步失败时，驱动写一行到进程的标准错误（`mesa_loge`，Windows 上同时进调试器输出）。失败分五种：`va_heap`、`bo_alloc`、`vm_bind`、`cpu_map`、`bo_alloc_host`。每种失败在一个逻辑设备上只写第一次，之后只计数。前四种是设备一侧的失败，格式如下；`bo_alloc_host` 是主机内存不足，格式见本节后文。

```
MESA: error: panvk: out of device memory: <池或对象> needs 0x<字节> bytes (align 0x<对齐>): <哪一步失败>; GPU VA used 0x<已用> of 0x<上限> [0x<起>, 0x<止>), largest free block 0x<最大空洞>; first <种类> failure on this device, later ones are counted
```

| 字段 | 取值 |
|---|---|
| 池或对象 | 命令缓冲内的池：`TLS pool`（WLS）、`Command buffer descriptor pool`、`Command buffer CS pool`；命令池的 `Command pool shared TLS`；设备级池的名字；应用的 `vkAllocateMemory`；D3D12 堆的导入 `D3D12 heap import`（取不到地址、BO 导入失败与 vm_bind 失败三种，按给定地址取不到不计入，见 [GPU 地址的参考](../../../d3d12/memory/gpu-va/reference.md)的"失败行、跨档行与建成行"）；队列的 `descriptor ring buffer` 与 `CS tracebuf`；稀疏绑定的 `sparse blackhole BO`；其余内部 BO 写 `driver-internal BO` |
| 哪一步失败 | `GPU VA heap has no free block that large (util_vma_heap_alloc returned 0)`：驱动的地址堆不够（种类 `va_heap`）；`pan_kmod_vm_bind returned <n>`：映射或驻留失败（`vm_bind`）；`pan_kmod_bo_mmap failed`：CPU 映射失败（`cpu_map`）。后两种的 NTSTATUS 在上一行 kmod 后端自己的日志里。建分配失败（`bo_alloc`）的三种文字见下表 |
| 已用、上限、最大空洞 | 出错时刻地址堆的已用量、总量与最大连续空闲块，都是十六进制字节数 |

建分配失败（种类 `bo_alloc`）时"哪一步失败"的文字，按 kmod 后端交回的原因写，对齐恒为 0：

| 原因 | 文字 |
|---|---|
| 内核调用返回失败，或返回成功但没有给句柄（OS 状态为 0） | `pan_kmod_bo_alloc failed: <内核调用名> returned OS status 0x<NTSTATUS>`，Windows 上内核调用名是 `D3DKMTCreateAllocation2` |
| 后端不支持请求的参数 | `pan_kmod_bo_alloc refused the request: the kmod backend does not support <参数>`，参数是 `PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT` 或 `a zero-sized BO` |
| 后端没有给原因 | `pan_kmod_bo_alloc returned NULL (the kmod backend gave no reason)` |

建分配时主机内存不足（种类 `bo_alloc_host`）另用一行。这时没有调用内核，GPU 内存与地址堆都没有不足；这一行不写 VA 用量，也没有 OS 状态：

```
MESA: error: panvk: out of host memory: <池或对象> needs 0x<字节> bytes of GPU memory, but the host allocator returned NULL for the <对象字节数>-byte <对象名> object that pan_kmod_bo_alloc needs; first bo_alloc_host failure on this device, later ones are counted
```

对象名与对象字节数是 kmod 后端分不出的那个对象，Windows 上是 `pan_wddm_kmod_bo`、248 字节（开发板实测）。应用收到的是 `VK_ERROR_OUT_OF_HOST_MEMORY`。

两种原因在开发板取值下的全文（`driver-internal BO`、0xa00000 字节、`STATUS_NO_MEMORY`）：

```
MESA: error: panvk: out of host memory: driver-internal BO needs 0xa00000 bytes of GPU memory, but the host allocator returned NULL for the 248-byte pan_wddm_kmod_bo object that pan_kmod_bo_alloc needs; first bo_alloc_host failure on this device, later ones are counted
MESA: error: panvk: out of device memory: driver-internal BO needs 0xa00000 bytes (align 0x0): pan_kmod_bo_alloc failed: D3DKMTCreateAllocation2 returned OS status 0xC0000017; GPU VA used 0x120600 of 0xfe000000 [0x202000000, 0x300000000), largest free block 0xfde00000; first bo_alloc failure on this device, later ones are counted
```

设备销毁时，出过失败或 VA 峰值超过堆的一半，再写一行汇总：

```
MESA: warning: panvk: GPU VA peak 0x<峰值> of 0x<上限>; allocation failures va_heap <n>, bo_alloc <n>, vm_bind <n>, cpu_map <n>, bo_alloc_host <n>
```

没出过失败时这一行是 `MESA: info:`；地址堆没有建好时不写。

## 导入被拒的日志行

拒绝导入时写一行原因，字段是对象、句柄类型、格式、行距。同一个原因只写第一次，之后只计数，计数到 1、10、100 的倍数时再写一行并附次数。

```
MESA: error: panvk: <对象> rejected: handleType 0x<值> (<名字>), VkFormat <值>, DXGI_FORMAT <值>, row pitch <字节>, reason: <原因> (this reason <次数> times)
```

| 字段 | 取值 |
|---|---|
| 对象 | `vkCreateImage external memory`、`vkAllocateMemory import`、`vkGetMemoryWin32HandlePropertiesKHR`、`vkBindImageMemory imported memory` |
| 原因 | `handle type is not D3D11_TEXTURE_BIT`、`format is not in the linear import table`、`row pitch is not a multiple of 64 bytes`、`row pitch is smaller than one row of pixels`、`image is not linearly tiled`、`allocationSize is larger than the shared allocation` |

大小不够另写一行，附要的字节数与共享分配的表面描述，计数单独统计：

```
MESA: error: panvk: <对象> rejected: handleType 0x8 (D3D11_TEXTURE_BIT), <要的字节数> bytes wanted, the shared allocation is <宽>x<高> pitch <行距> DXGI_FORMAT <值> with <请求字节数> bytes requested (<按页取整后的字节数> in 4 KiB pages), reason: allocationSize is larger than the shared allocation (this reason <次数> times)
```

对象是 `vkAllocateMemory import`（`allocationSize` 大于取整后的大小），或 `vkBindImageMemory imported memory`（按导入行距重建的布局大于 BO）。

## 支持的外部内存句柄与格式

句柄类型只接受一位：`VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT`（值为 `0x8`）。同一枚举里 `D3D11_TEXTURE_KMT_BIT`（`0x10`）与其它位一律拒绝。

线性可用表按导入侧的 DXGI 格式对照，8 项：

| VkFormat | 值 | DXGI_FORMAT | 值 | 每像素字节 |
|---|---|---|---|---|
| `B8G8R8A8_UNORM` | 44 | `B8G8R8A8_UNORM` | 87 | 4 |
| `B8G8R8A8_SRGB` | 50 | `B8G8R8A8_UNORM_SRGB` | 91 | 4 |
| `R8G8B8A8_UNORM` | 37 | `R8G8B8A8_UNORM` | 28 | 4 |
| `R8G8B8A8_SRGB` | 43 | `R8G8B8A8_UNORM_SRGB` | 29 | 4 |
| `A2B10G10R10_UNORM_PACK32` | 64 | `R10G10B10A2_UNORM` | 24 | 4 |
| `R16G16B16A16_SFLOAT` | 97 | `R16G16B16A16_FLOAT` | 10 | 8 |
| `B5G6R5_UNORM_PACK16` | 5 | `B5G6R5_UNORM` | 85 | 2 |
| `B5G5R5A1_UNORM_PACK16` | 7 | `B5G5R5A1_UNORM` | 86 | 2 |

行距要求：64 字节的整数倍，且不小于宽度乘每像素字节数。分配大小要求：`allocationSize` 不大于共享分配的请求字节数按 4 KiB 向上取整后的大小。
