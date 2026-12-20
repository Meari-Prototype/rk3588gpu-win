---
id: VID-ENC-JSYS
title: JPEG 编码的系统接入
paths: []
state: 不实施
---
# JPEG 编码的系统接入

系统组件经标准途径使用 VEPU121。按系统文档，硬件 JPEG 编码属于相机栈：相机驱动在拍照口直接输出 JPEG，或相机厂商提供的硬件 JPEG 编码组件由拍照流程加载；它们调用本驱动的 JPEG 编码。本项目没有可接入开发板的实体相机，相机一侧的接入无法实现与测试，不实施，列入首页的已知限制。

文档状态：占位。待写：系统规则、设计、接口与测试。

## 职责

- 负责：（待写）。
- 不负责：（待写）。

## 代码位置

| 文件 | 内容 |
|---|---|
| （待写） | （待写） |

## 验证

本模块不实施：本项目没有可接入开发板的实体相机，相机一侧没有可运行的代码、单测或切片。JPEG 编码核本身的验证归 [JPEG 编码](../jpeg/README.md)（`VID-ENC-JPEG`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[JPEG 编码](../jpeg/README.md)（`VID-ENC-JPEG`）
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
