---
id: VK-DEV-NSYNC
title: 原生栅栏的 GPU 侧等待与信号
paths: []
state: 等系统开放
---
# 原生栅栏的 GPU 侧等待与信号

本模块在命令流的前导与收尾里放 GPU 侧的等待与写值，使原生栅栏的等待与信号在 GPU 上完成。缺省关闭。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）
<!-- docs-tree:deps:end -->
