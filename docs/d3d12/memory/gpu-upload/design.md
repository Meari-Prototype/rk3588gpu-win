# GPU 上传堆的设计

本文件写 GPU 上传堆在本平台上的堆属性换算、运行时与驱动的分工，以及能力 1080 的回答依据。接口、日志行与探针字段见 [reference.md](reference.md)。

## 概述

`D3D12_HEAP_TYPE_GPU_UPLOAD` 是 CPU 可访问的显存堆。它像上传堆一样由 CPU 写入，但堆上的资源不必先复制到默认堆再使用 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:145-153]；上传堆上的资源固定为 `GENERIC_READ`，GPU 上传堆上的资源可以处在拷贝目标、无序访问等状态 [推断]。状态的差别只在运行时一侧，本驱动不参与。

运行时把 API 的堆类型换算成 `D3D12_HEAP_PROPERTIES` 的 CPU 页属性与内存池，再交给驱动的 `pfnCreateHeapAndResource`。DDI 的堆描述没有堆类型一项，只有内存池、CPU 页属性与标志 [SDK: um/d3d12umddi.h:316-328]，因此驱动看到的是普通的 CPU 可见堆。

## 本平台上的换算

本适配器报 UMA 为真、缓存一致为假（[能力查询](../../loading/caps/design.md)的 1002 一行）。按规范，此时 GPU 上传堆换算为 L0、写合并 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:70-79]：

| 项 | API 取值（`D3D12_HEAP_PROPERTIES`） | DDI 取值（`D3D12DDIARG_CREATEHEAP_0001`） |
|---|---|---|
| CPU 页属性 | `D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE`（2） | `D3D12DDI_CPU_PAGE_PROPERTY_WRITE_COMBINE`（1） |
| 内存池 | `D3D12_MEMORY_POOL_L0`（1） | `D3D12DDI_MEMORY_POOL_L0`（0） |

- 开发板实测（11_0）：`GetCustomHeapProperties` 返回 `props_cpu=2 props_pool=1`，与按架构换算的期望相同；驱动日志里这个堆的建堆行是 `MemoryPool=0 CPUPageProperty=1`。
- 对照：WARP 报 UMA 为真、缓存一致也为真，按规范换算成 `WRITE_BACK`（API 3、DDI 2），探针记录的 `props_cpu=3`。探针按 `ARCHITECTURE1` 的两位计算期望，不写死取值。

## 运行时与驱动的分工

| 一方 | 做什么 |
|---|---|
| 运行时 | 核对开发者模式；以能力 1080 决定 `GPUUploadHeapSupported`；把堆类型换算成 CPU 页属性与内存池；拒绝共享标志；决定堆上资源可用的状态 |
| 驱动 | 回答 1080；把运行时交来的堆描述当普通 CPU 可见堆建出；映射、分配 GPU 地址；把放置的缓冲按普通缓冲处理 |

- 规范的换算与支持判定见 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:70-115]。
- GPU 上传堆不收共享标志（`SHARED`、`SHARED_CROSS_ADAPTER`、`ALLOW_DISPLAY`）[参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:157-162]；开发板实测带 `SHARED` 的同类堆由运行时返回 `0x80070057`，探针只记录这个返回值。
- 堆上的缓冲由运行时按堆类型取初始状态；本驱动的放置缓冲、映射与 GPU 地址路径不区分堆类型（[缓冲资源](../buffers/design.md)）。

## DDI 上看到的参数

开发板实测（11_0、两个架构相同）：64 KiB 的 GPU 上传堆在 `pfnCreateHeapAndResource` 的入参行是：

```
ByteSize=65536 Alignment=65536 MemoryPool=0 CPUPageProperty=1 Flags=0x2e CreationNodeMask=1 VisibleNodeMask=1
```

`Flags=0x2e` 是普通 CPU 可见堆的一组标志：`NON_RT_DS_TEXTURES`（0x2）、`BUFFERS`（0x4）、`COHERENT_SYSTEMWIDE`（0x8）与 `RT_DS_TEXTURES`（0x20）。上传堆、回读堆、自定义 CPU 可见堆在开发板上同样是 `Flags=0x2e`。DDI 的堆标志没有堆类型一项，写监视、共享等 API 标志也不会到达驱动。

## 开发者模式

GPU 上传堆只在开发者模式打开时可用 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:96]。开发者模式由运行时核对，驱动不读注册表，也不按它改变 1080 的回答。开发板实测：`AllowDevelopmentWithoutDevLicense` 为 `REG_DWORD 0x1`。

## 驱动不另建路径

- DDI 没有堆类型，驱动无法分辨 GPU 上传堆与上传堆，按堆类型分支没有依据。
- L0、写合并的堆已经能由 CPU 映射、有 GPU 地址、能作拷贝目标与无序访问的缓冲（[缓冲资源](../buffers/design.md)、[CPU 映射与缓存属性](../cpu-access/README.md)）。
- 因此驱动只在 1080 回答这一位上参与；堆的建删、映射、放置与 GPU 地址沿用现有路径。

## 核心级设备上的拒绝

开发板实测（缺省等级 1_0_CORE，当时驱动缺省报核心级）：`GPU_UPLOAD` 的提交缓冲在 `CreateCommittedResource` 处返回 `0x80070057`，用户态驱动日志里没有这个堆的入口行，说明运行时在调用驱动之前拒绝。具体校验条件没有文档，未认定 [推断]。同一台核心级设备上，自定义 L0 堆与已有内存堆都能建成；因此这是运行时对 GPU 上传堆的拒绝，不是驱动的缺陷。

探针在核心级设备上把这个子测试记为 SKIP，不按失败计数：返回值不反映驱动。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 1080 在 NULL、core、generic 与 11_0 都报真 | 集成显卡上这一位恒为真；本驱动的堆不分种类，CPU 可映射的堆同样有 GPU 地址，与 `ComputeOnlyCustomHeapSupported`（能力 1081）报真的理由相同 | 只在 11_0 报真（核心级设备同样能建 CPU 可见的自定义堆，没有按等级区分的依据） | [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:105]；[缓冲资源](../buffers/design.md) |
| 驱动不另建 GPU 上传堆路径 | DDI 没有堆类型；L0、写合并的堆已满足这类堆的要求 | 按堆类型分支（DDI 里没有可判的字段） | [SDK: um/d3d12umddi.h:316-328] |
| 不另加开关 | 开发者模式由运行时核对，驱动读注册表只会多一处与运行时不一致的状态 | 驱动读注册表决定 1080 的回答 | [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:96] |
| 回答只写 `L1MemoryFullyCpuAccessible`，其余字节清零 | 结构只有一个 `BOOL`；运行时按 `DataSize` 核对，超出结构的字节不写 | 按 `DataSize` 写满（会越过结构） | [SDK: um/d3d12umddi.h:11906-11909] |
