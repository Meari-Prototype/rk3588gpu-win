---
id: D12-PRES
title: 呈现与 DXGI
paths: []
---
# 呈现与 DXGI

DXGI 函数表提供 D3D12 需要的能力与显示模式。可显示资源把交换链缓冲报告成可显示。flip 呈现把呈现转到运行时回调。直接翻转与多平面能力按显示输出的规则回答。

共用数据：可显示资源的格式与[纹理与格式](../textures/README.md)的格式表共用。直接翻转与多平面的条件来自显示输出的扫描与叠加规则。

边界：DXGI 函数表只填 D3D12 需要的项，D3D10 与 D3D11 的 DXGI 归 D3D 用户态驱动；扫描、翻页与多平面叠加归显示输出。

现状：DXGI 表 1.4 与 1.6.1 的十三项、设备核心表的呈现私有数据大小、命令列表表的 `pfnPresent` 与 `pfnBlt`、格式能力位 `DISPLAY` 与 `MULTIPLANE_OVERLAY`、交换链缓冲的可显示建法与直接翻转候选的判定已实现。上板步骤见[图形探针](../testing/probe-graphics/README.md)、[flip 呈现](flip-present/platform.md)与[直接翻转](direct-flip/testing.md)。

## 下级模块

<!-- docs-tree:begin -->
- [DXGI 函数表](dxgi-ddi/README.md)（`D12-PRES-DXGI`）：D3D12 的 DXGI 表各项：Gamma 能力、显示模式、资源优先级、Blt 等。
- [可显示资源](displayable/README.md)（`D12-PRES-DISP`）：交换链缓冲作可显示资源，8 位、10 位与 FP16。
- [flip 呈现](flip-present/README.md)（`D12-PRES-FLIP`）：呈现转到运行时回调；同步间隔与撕裂。
- [直接翻转与多平面能力](direct-flip/README.md)（`D12-PRES-DFLIP`）：按显示输出的规则回答直接翻转条件与多平面能力。
<!-- docs-tree:end -->
