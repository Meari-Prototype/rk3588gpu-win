---
id: D12-CMD-TSQ
title: 时间戳查询
paths:
  - mesa:src/panfrost/d3d12/d3d12_query_heap.h
  - mesa:src/panfrost/d3d12/d3d12_query_heap.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/d3d12_query_area.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cmd.h
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 时间戳查询

时间戳查询堆、EndQuery 与查询解析。

## 本目录的文件

- [design.md](design.md)：本驱动收哪些查询堆、建立参数的校验规则、对象与生命周期、命令列表一方的三项、日志行与设计选择。
- [reference.md](reference.md)：表项与入参、堆对象对命令一方的只读查询、日志行、电脑上的检查。
- [testing.md](testing.md)：单测分组与上板要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
