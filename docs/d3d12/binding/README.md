---
id: D12-BIND
title: 描述符与根签名
paths: []
---
# 描述符与根签名

描述符堆与根签名共同决定一次着色器调用能看见哪些资源。描述符堆管 CPU 侧与着色器可见两类堆，描述符拷贝与缓冲视图把资源写成描述符。根签名给出布局，根参数按布局把描述符表与根常量交给 GPU。硬件资源表接入把外部管理的描述符数组交给 PanVK。

共用数据：根签名布局是描述符堆、根参数与资源访问降低三处共用的约定。描述符的大小由驱动决定，堆内偏移是绑定与着色器降低之间的接口。

边界：纹理与缓冲的视图格式与资源本身归[纹理与格式](../textures/README.md)与[内存与缓冲资源](../memory/README.md)。着色器侧的访问降低归[DXIL 着色器与计算管线](../shaders/README.md)与[图形着色器](../gfx-shaders/README.md)。

## 现状

描述符堆、描述符拷贝、缓冲视图、根签名、计算根参数与硬件资源表接入都已接上。着色器可见的 CBV/SRV/UAV 堆与采样器堆持有 GPU 内存，并各自带外部描述符集。缓冲视图写入 CBV、原始缓冲、结构化缓冲、类型化缓冲与 UAV 计数器。计算上传在堆代数变化时一次绑定三套集合，并按根签名的字数写入推常量。采样器视图、纹理视图、RTV、DSV、图形根参数与命令列表填表尚未接上。

## 下级模块

<!-- docs-tree:begin -->
- [描述符堆](descriptor-heaps/README.md)（`D12-BIND-DHEAP`）：四类描述符堆，着色器可见与 CPU 侧两种。
- [描述符拷贝](descriptor-copy/README.md)（`D12-BIND-DCOPY`）：CopyDescriptors 与 CopyDescriptorsSimple。
- [缓冲视图](buffer-views/README.md)（`D12-BIND-BVIEW`）：CBV，原始、结构化、类型化缓冲的 SRV 与 UAV，计数器与空描述符。
- [根签名](root-signature/README.md)（`D12-BIND-RSIG`）：1.0～1.2 版根签名与布局，64 双字上限。
- [根参数（计算）](root-arguments/README.md)（`D12-BIND-RARG`）：计算根参数与描述符堆的设置，脏标记与上传。
- [硬件资源表接入](heap-tables/README.md)（`D12-BIND-HTAB`）：让 PanVK 把外部管理的描述符数组当资源表绑定。
<!-- docs-tree:end -->
