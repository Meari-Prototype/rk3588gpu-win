---
id: DSP-PRES
title: 内核侧呈现
paths: []
---
# 内核侧呈现

`DxgkDdiPresent` 收到一帧后，驱动按标志分成几路处理：flip 帧只接受，不写 DMA；blit 与颜色填充帧在空上下文里由 CPU 完成，或在登记过拷贝模板的应用上下文里由 GPU 拷贝；主表面分配在创建时被识别，放进可扫描内存段；直接翻转另外向系统报告能力，并在每帧翻页时按分配记录核对。几路共用显示上下文 `Dev->Disp`、呈现计数与 0xE03 的呈现状态。扫描地址的写入、垂直同步、扫描行、光标、叠加与颜色归[扫描与翻页](../scanout/README.md)（`DSP-SCAN`）。

呈现只决定这一帧接不接受、要不要生成命令；画面什么时候上屏由扫描地址与垂直同步决定。flip 帧返回成功不表示像素已经到达屏幕，dwm 的合成结果与应用的交换链缓冲仍要经翻页路径送交显示控制器。

## 下级模块

<!-- docs-tree:begin -->
- [flip 类 Present](flip-present/README.md)（`DSP-PRES-FLIP`）：接受 flip 呈现，不生成 GPU 命令。
- [主表面](primary/README.md)（`DSP-PRES-PRIM`）：识别主表面分配，把它放进可扫描内存段。
- [blit 与颜色填充类 Present](blt-present/README.md)（`DSP-PRES-BLT`）：内核态 Present 的 blit 与颜色填充。
- [直接翻转](independent-flip/README.md)（`DSP-PRES-IFLIP`）：程序的交换链缓冲满足条件时直接翻页，不经 dwm 合成。
<!-- docs-tree:end -->
