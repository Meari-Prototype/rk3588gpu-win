---
id: DSP-PROT-SECM
title: 安全内存与 GPU 保护模式
paths: []
state: 不实施
---
# 安全内存与 GPU 保护模式

启动 OP-TEE 并划出安全内存，供 GPU 保护模式使用。

- 文档状态：占位。待写：设计、接口、测试。

## 职责

- 负责：让 GPU 在受保护的内存区域中执行。
- 限制：要先改固件启动 OP-TEE 并划安全内存；做了也没有能用它的已认证 DRM，因此不实施。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->
