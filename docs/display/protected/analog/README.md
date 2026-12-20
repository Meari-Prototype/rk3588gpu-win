---
id: DSP-PROT-ANLG
title: 模拟输出复制保护
paths: []
state: 不实施
---
# 模拟输出复制保护

SetTargetAnalogCopyProtection：没有模拟视频输出。

## 职责

- 不实施的原因：本板没有模拟视频输出，`SetTargetAnalogCopyProtection` 没有作用对象。
- 影响：模拟输出的复制保护不可用；数字输出不受影响。
- 替代：数字输出的保护由 HDCP 模块的结论承担（不实施，见[HDCP 加密](../hdcp-encryption/README.md)）。

## 代码位置

| 文件 | 内容 |
|---|---|
| （待写） | （待写） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
