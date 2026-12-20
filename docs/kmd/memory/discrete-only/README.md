---
id: KMD-MEM-DGPU
title: 独立显卡的显存接口
paths: []
state: 不实施
---
# 独立显卡的显存接口

交换范围、CPU 主机孔径与意外移除只用于独立显卡：本 GPU 是统一内存，没有 CPU 孔径，不能热拔。

- 文档状态：占位。待写：设计、接口、测试。

## 职责

- 负责：（待写）。
- 不负责：（待写）。

## 代码位置

| 文件 | 内容 |
|---|---|
| （待写） | （待写） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
