---
id: D12-MEM
title: 内存与缓冲资源
paths: []
---
# 内存与缓冲资源

堆是内存的容器。CPU 映射与缓存属性、GPU 地址、驻留、让出与收回分别管映射、地址与驻留状态；缓冲资源与内存对象互通把堆里的缓冲交给 PanVK。

共用数据：堆的 64 KB 与 4 MB 对齐、GPU 地址范围是三处共用的约束；驻留与让出要和[队列与同步](../queues/README.md)的分页栅栏、下一次提交前的等待配合。

边界：纹理资源归[纹理与格式](../textures/README.md)；分配、页表与驻留在内核里的处理归 GPU 内核驱动。

## 现状

十个下级模块都已接上：建删堆、映射与解除映射、GPU 地址、提交与放置缓冲、五个资源查询、应用级驻留与逐出、让出与收回、把堆包成 PanVK 内存对象，以及 GPU 上传堆、从已有内存建堆与写监视堆。堆与缓冲建在运行时分配上，GPU 地址从内部逻辑设备的地址堆取。纹理资源已接上：`pfnCreateHeapAndResource` 对不是 `D3D12DDI_RT_BUFFER` 的资源带着解析出的堆与偏移交纹理模块（`d3d12_texture_create_at`）。分配信息与子资源信息两类查询也交纹理模块；虚拟地址与分配句柄对纹理回 0，见[缓冲资源的参考](buffers/reference.md)的查询表。保留资源与平铺入口已接上：堆描述、`hHeap` 与基资源都为空的 `pfnCreateHeapAndResource` 建保留资源，块映射把它的块映射到堆的 64 KiB 偏移上；堆仍被映射时销毁，这些块改成 NULL 并绑回零页（[平铺与保留资源](../tiled/README.md)）。打开堆与资源（`pfnOpenHeapAndResource`）已接上：共享堆与资源、已有系统内存堆都经 `d3d12_shared_open` 打开。

GPU 上传堆：能力 1080 报 `L1MemoryFullyCpuAccessible=TRUE`，开发板上 `GPU_UPLOAD` 堆按 L0、写合并建成，CPU 写与 GPU 读、GPU 写与 CPU 读两个方向的内容一致。从已有内存建堆：三种来源在开发板上打开为 L0、`WRITE_BACK`（写合并来源为 `WRITE_COMBINE`）、只放缓冲的堆，GPU 读与 GPU 写两个方向都与应用的内存一致；内核驱动不另报 `ExistingSysMem`。写监视堆：后备由运行时一侧安排，`GetWriteWatch` 报告写入的三页，驱动一侧的建堆参数与普通 CPU 可见堆相同。

内存入口在开发板上可用：设备创建成功之后，`d3d12probe -mem` 的建堆、映射、放置、驻留与三类新堆的子测试都能运行。

## 下级模块

<!-- docs-tree:begin -->
- [堆](heaps/README.md)（`D12-MEM-HEAP`）：四种堆类型与标志，64 KB 与 4 MB 对齐，堆的建删。
- [CPU 映射与缓存属性](cpu-access/README.md)（`D12-MEM-CPU`）：映射与解除映射；上传堆写合并，回读堆的缓存处理。
- [GPU 地址](gpu-va/README.md)（`D12-MEM-GVA`）：GPU 地址的预留与映射，避开运行时要求的范围。
- [驻留](residency/README.md)（`D12-MEM-RES`）：MakeResident 与 Evict；分页栅栏在下一次提交前等待。
- [缓冲资源](buffers/README.md)（`D12-MEM-BUF`）：提交与放置缓冲；分配信息查询。
- [内存对象互通](memory-interop/README.md)（`D12-MEM-INTOP`）：把 D3D12 堆包成 PanVK 的内存对象，缓冲按偏移绑定。
- [让出与收回](offer-reclaim/README.md)（`D12-MEM-OFFER`）：OfferResources 与 ReclaimResources。
- [GPU 上传堆](gpu-upload/README.md)（`D12-MEM-GUPL`）：GPU_UPLOAD 堆类型与 GPUUploadHeapSupported。
- [从已有内存建堆](existing-heaps/README.md)（`D12-MEM-EXIST`）：OpenExistingHeapFromAddress 与 OpenExistingHeapFromFileMapping；内核要接受已有系统内存的分配。
- [写监视堆](write-watch/README.md)（`D12-MEM-WWAT`）：ALLOW_WRITE_WATCH 堆、ManualWriteTrackingResource 与 ComputeOnlyWriteWatch。
<!-- docs-tree:end -->
