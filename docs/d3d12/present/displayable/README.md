---
id: D12-PRES-DISP
title: 可显示资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_present_rules.h
  - mesa:src/panfrost/d3d12/tests/d3d12_displayable_test.c
---
# 可显示资源

D3D12 的交换链缓冲作可显示资源的判定与建法：哪种资源可显示、按哪种布局建、两级私有数据与分配私有标志写什么。

## 本目录的文件

- [design.md](design.md)：可显示资源的判定规则、建法计划（布局类别、行距、最小分配大小、私有标志、两级私有数据）与开关档位。

## 职责

- 负责：交换链缓冲的可显示判定与建法计划。判定的条件是 `PRIMARY` 堆、二维纹理、宽高 1～16384、单 mip、单层、单采样、行主序与可显示格式；计划给出布局类别、行距、最小分配大小、分配私有标志、资源级私有数据 `RKG_SURF_PRIV` 与是否置分配的 `PRIMARY` 标志。
- 不负责：DXGI 表的装表与表里各项，归 [DXGI 函数表](../dxgi-ddi/README.md)（`D12-PRES-DXGI`）。
- 不负责：呈现与 Blt 的出参，归 [flip 呈现](../flip-present/README.md)（`D12-PRES-FLIP`）。
- 不负责：直接翻转的候选判定与多平面能力，归[直接翻转与多平面能力](../direct-flip/README.md)（`D12-PRES-DFLIP`）。
- 不负责：内核按表面描述核对分配与选段，归[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）；dwm 打开缓冲时的核对，归 D3D 用户态驱动。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_present_rules.h` | 判定、建法计划、开关档位的解析与可显示格式表（纯函数，header-only） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_displayable_test.c` | 本模块的单测（`D12-PRES-DISP`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->
