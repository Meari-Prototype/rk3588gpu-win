---
id: VRT-PART-HUMEM
title: 分区宿主机的热更新内存保存
paths: []
state: 不实施
---
# 分区宿主机的热更新内存保存

上级：[GPU 分区](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本文件说明 `Save/RestoreMemoryForHotUpdate` 的系统路径，以及当前 PARAV 为什么不需要这对回调。

## 结论

当前不实施这对回调。它们服务 GPUP 的热驱动更新，不是现有 PARAV 的显存保存接口。

`DXGVIRTUALGPUMANAGER_PARAV::SaveKsrState` 只清除输出大小并返回成功。PARAV 不调用 `DxgkDdiSaveMemoryForHotUpdate` 或 `DxgkDdiRestoreMemoryForHotUpdate`。

当前驱动也不提供 GPUP 分区接口。不能因为本平台有 PARAV，就认定必须保存分区显存。

## 系统什么时候调用

`DpiFdoInitializeGpuVirtualization` 取得完整 GPUP 分区接口后，才查询类型 30 `GPUPCAPS`。`HotDriverUpdate` 是位 1。[SDK: shared/d3dkmddi.h:2531-2554]

保存路径如下：

`DpiSriovDetach` → `DpiKsrDoKsrSave` → `DpiKsrSaveMemoryCallback` → `DpiDxgkDdiSaveMemoryForHotUpdate`。

`DpiKsrSaveMemoryCallback` 检查 `HotDriverUpdate`，再经驱动初始化表调 `DxgkDdiSaveMemoryForHotUpdate`。两个热更新字段从 WDDM 2.6 起存在。[SDK: km/dispmprt.h:2975-2977]

适配器启动时，`DpiKsrRestoreAdapterDriverState` 逐块取得持久化内存，并经 `DpiDxgkDdiRestoreMemoryForHotUpdate` 恢复。`DpiKsrRestoreMemoryCallback` 最后发出 `RestoreComplete`。

这些函数属于 GPUP 的 KSR 保存与恢复路径。PARAV 管理器有自己的状态入口，但它的保存实现为空，不能据此认定会调用厂商内存 DDI。

## 它解决什么问题

GPUP 分区归多台虚拟机使用时，热更新前要保存各分区正在使用的显存。更新后再恢复内容，虚拟机不必重建全部资源。内容所有者是虚拟机，不是显示驱动。

## 当前平台的做法

- 设备停与起之间，应用与 dwm 的分配由用户态驱动销毁并重建。系统不要求当前内核驱动保住显存内容。
- 停设备时只保留交回画面用的固件帧缓冲扫描块。它属于交回流程，不属于热更新内存保存。做法见[状态交回](../../../display/boot-bugcheck/stop-handback/README.md)。
- 其余显存随设备停止释放。

## 代价与重新评估条件

- 更新期间运行的三维程序会收到设备移除。程序必须重建资源，否则持续报设备丢失。
- 尚未提交到屏幕的画面不保留，更新后需要重建。
- 当前 PARAV 路径不因缺少这对回调而失去已有渲染能力。
- 将来若另做 GPUP，并声明 `GPUPCAPS.HotDriverUpdate`，必须同时设计内存保存、恢复与分区隔离。不能单独补上两个空回调。
