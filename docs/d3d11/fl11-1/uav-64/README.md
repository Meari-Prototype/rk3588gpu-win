---
id: D11-F111-UAV64
title: 64 个可读写资源槽
paths:
  - mesa:src/gallium/drivers/panfrost/pan_image_slots.h
---
# 64 个可读写资源槽

可读写资源的槽位扩展到 64 个，计数器的着色器缓冲槽上限提高到 32。

## 职责

- 负责：可读写资源的图像槽扩展到 64 个。
- 负责：计数器的着色器缓冲槽上限提高到 32。
- 依赖：`D11-UAV-BIND`（绑定）。槽位约定由它定义，64 个槽扩展同一约定。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 图像槽掩码采用 64 位的原因，以及描述符表的长度 |
