---
id: D12-MEM-BUF
title: 缓冲资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_test.c
---
# 缓冲资源

缓冲描述的规则：D3D12 缓冲描述的校验、分配信息、放置偏移与缓冲的 GPU 地址，缓冲对象的建删（提交缓冲与放置缓冲），以及五个资源查询（地址、分配信息、子资源、所在堆的分配句柄）。

## 职责

- 负责：缓冲描述 `D3D12DDIARG_CREATERESOURCE_0109` 的逐字段校验（`ResourceType`、`Width`、`Height`、`DepthOrArraySize`、`MipLevels`、`Format`、`SampleDesc`、`Layout`、`Flags` 与 `CreateAtVirtualAddress`）；分配信息（数据大小按 64 KiB 向上取整，数据对齐 64 KiB）；放置偏移（64 KiB 对齐、偏移加大小不超过堆、堆的类别位）；缓冲的 GPU 地址等于堆的地址加放置偏移。
- 负责：缓冲对象（`d3d12_resource.c/.h`）的建立与销毁。提交缓冲先建堆、再在偏移 0 上建缓冲；放置缓冲用已有的堆与描述里的偏移；缓冲不持有分配，显存归堆；清除值对缓冲没有意义，忽略。
- 不负责：堆的描述与地址堆的容纳判定，归[堆](../heaps/README.md)（`D12-MEM-HEAP`）。
- 不负责：GPU 地址的取用与运行时预留范围的裁剪，归[GPU 地址](../gpu-va/README.md)（`D12-MEM-GVA`）。
- 不负责：驻留、让出与收回，归[驻留](../residency/README.md)（`D12-MEM-RES`）与[让出与收回](../offer-reclaim/README.md)（`D12-MEM-OFFER`）。
- 不负责：把缓冲绑到 PanVK 内存对象的偏移上，归[内存对象互通](../memory-interop/README.md)（`D12-MEM-INTOP`）。
- 负责：五个资源查询（`pfnCheckResourceVirtualAddress`、`pfnCheckResourceAllocationInfo`、`pfnCheckExistingResourceAllocationInfo`、`pfnCheckSubresourceInfo`、`pfnCheckResourceAllocationHandle`）。缓冲的地址、分配信息、子资源 0 与所在堆的分配句柄由对象回答；纹理与没建出的对象回 0 或 `UINT64_MAX` 并写原因。
- 不负责：纹理资源，归[纹理与格式](../../textures/README.md)（`D12-TEX`）；分配、页表与驻留的内核处理，归 GPU 内核驱动。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_resource_rules.h` | 本模块的纯函数：缓冲描述的校验、分配信息、放置偏移、堆的类别位判定与缓冲的 GPU 地址；同一头文件里还有 GPU 地址模块的预留范围裁剪 |
| mesa 的 `src/panfrost/d3d12/d3d12_resource.c/.h` | 缓冲对象：私有内存大小、提交缓冲与放置缓冲的建立、销毁与五个资源查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | memory 一区的填表（堆、资源与五个查询）、`pfnCreateHeapAndResource` 的三种用法分派（提交缓冲、只建堆、放置缓冲）与两种销毁 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_resource_rules_test.c` | 本模块与 GPU 地址模块的纯函数单测（`D12-MEM-BUF`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_resource_test.c` | 缓冲对象的单测（`D12-MEM-BUF (object)`） |

## 本目录的文件

- [design.md](design.md)：校验规则、分配信息、放置偏移、缓冲地址、五个资源查询与设计选择。
- [reference.md](reference.md)：纯函数的接口、接受的取值、拒绝的字段与原因短语、常量。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）、[纹理与格式](../../textures/README.md)（`D12-TEX`）、[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）
<!-- docs-tree:deps:end -->
