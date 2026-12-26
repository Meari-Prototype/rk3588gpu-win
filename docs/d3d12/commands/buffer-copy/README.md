---
id: D12-CMD-BCOPY
title: 缓冲拷贝与立即写入
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_copy.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_tcopy_rules.h
  - mesa:src/panfrost/d3d12/d3d12_resource.c
---
# 缓冲拷贝与立即写入

缓冲拷贝、立即写入与原子拷贝。

## 本目录的文件

- [design.md](design.md)：四个表项（拷贝三项与立即写入）的判定与录制规则。
- [reference.md](reference.md)：入口、参数结构、返回值与日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
