---
id: D12-CMD-BBAR
title: 缓冲与全局屏障
paths:
  - mesa:src/panfrost/d3d12/d3d12_barrier_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_barrier.c
---
# 缓冲与全局屏障

缓冲与纹理的转换、UAV 屏障与拆分屏障；CSF 子队列等待与缓存冲洗。

## 本目录的文件

- [design.md](design.md)：四类屏障项的判定、状态换算表、拆分标志与一次调用合成一条全局屏障的规则。
- [reference.md](reference.md)：入口、纯函数头、固定掩码与日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
