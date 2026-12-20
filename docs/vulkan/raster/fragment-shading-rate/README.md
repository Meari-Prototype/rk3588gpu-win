---
id: VK-RAST-FSR
title: 片元着色速率
paths: []
state: 不实施
---
# 片元着色速率

VK_KHR_fragment_shading_rate：Mali-G610（v10）没有可变速率着色硬件，规范要求的 2×2、2×1 粗粒度着色做不出；按全速率着色冒充不符合规范。

## 职责

- 负责：记录这一扩展不实施的结论、硬件原因与依据。
- 不负责：扩展与管线的实现、探针与切片。驱动不报 `VK_KHR_fragment_shading_rate`，也不报 `pipelineFragmentShadingRate` 特性。

## 硬件原因

- 本驱动的 v10 指令表（`src/panfrost/genxml/v10.xml`）没有可变速率着色的寄存器；v11 起的指令表有 `VRS Draw Rate`、`VRS Combiner` 与 `VRS Image Rate`。
- 型号表（`src/panfrost/model/pan_model.c`）里 v10 是 G610、G710、G310，v11 是 G715、G615。本项目的开发板是 G610，属于 v10。
- 规范要求这一扩展的实现至少支持 {2,2}、{2,1} 与 {1,1} 三档（`ext-src/vulkan-docs/chapters/primsrast.adoc` 第 1064～1072 行）。粗粒度着色让一次调用覆盖 2×2 或 2×1 像素，导数、辅助调用、样本掩码、有副作用的写与绘制时选变体都要随之改变。
- 没有硬件支持时，这些行为只能在着色器里模拟。本机没有模拟粗粒度着色的参考实现，也没有性能收益；按全速率着色冒充会违反上面引的规范条款，因此不实施。

## 依据

- 上游 PanVK 同样不实现：`src/panfrost/vulkan/panvk_vX_physical_device.c` 的两处注释写"We don't implement VK_KHR_fragment_shading_rate"。
- 设备档案的核对照实报出这一项缺项：[版本与档案核对](../../device-memory/profiles/README.md)（`VK-DEV-PROF`）的 Roadmap 2026 因此为 `supported=0 missing=1`。探针不为凑结论修改。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
