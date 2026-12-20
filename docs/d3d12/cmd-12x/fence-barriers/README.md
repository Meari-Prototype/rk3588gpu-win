---
id: D12-X12-FBAR
title: 栅栏屏障
paths: []
state: 等系统开放
---
# 栅栏屏障

栅栏屏障第 1 级（D3D12_FENCE_BARRIERS_TIER_1）：屏障完成时写栅栏，等待同一次命令列表执行里先写的栅栏。第 2 级要原生栅栏与用户态直接提交，随它们等系统开放。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
