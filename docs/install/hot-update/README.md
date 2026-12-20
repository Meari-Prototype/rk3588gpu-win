---
id: INS-HU
title: 驱动热更新
paths: []
---
# 驱动热更新

本模块记录不重启系统就替换 GPU 内核驱动这件事：Windows 一侧要求驱动实现什么、本项目的驱动现在是什么状态，以及装包脚本与板上检查脚本按什么判据工作。

## Windows 的接口

不重启系统更新显示驱动时，系统要求驱动交出并收回卡上的内存。这一对 DDI 在 WDDM 2.6 段里。

| 项 | 内容 | 依据 |
|---|---|---|
| 保存内存 | `DxgkDdiSaveMemoryForHotUpdate`，在 `DRIVER_INITIALIZATION_DATA` 的 `DxgkDdiSaveMemoryForHotUpdate` 槽位 | `[SDK: d3dkmddi.h:9901-9910]` `[SDK: dispmprt.h:2976]` |
| 恢复内存 | `DxgkDdiRestoreMemoryForHotUpdate`，槽位 `DxgkDdiRestoreMemoryForHotUpdate` | `[SDK: d3dkmddi.h:9936-9945]` `[SDK: dispmprt.h:2977]` |
| 版本 | 两个 DDI 都在 `DXGKDDI_INTERFACE_VERSION_WDDM2_6` 及以上 | `[SDK: d3dkmddi.h:9826、9947]` |
| 回调 | `DxgkCbSaveMemoryForHotUpdate`，在 `DXGKRNL_INTERFACE` 里，驱动用它把要留的内存交给系统 | `[SDK: dispmprt.h:2159]` `[SDK: d3dkmddi.h:9871-9879]` |
| IRQL | 两个 DDI 与回调都要求 `PASSIVE_LEVEL` | `[SDK: d3dkmddi.h:9904、9939、9874]` |

| 结构 | 字段 | 含义 |
|---|---|---|
| `DXGKARG_SAVEMEMORYFORHOTUPDATE` | `Flags.CancelHotUpdate` | 置 1 表示这次热更新取消 `[SDK: d3dkmddi.h:9881-9897]` |
| `DXGKARG_RESTOREMEMORYFORHOTUPDATE` | `Flags.RestoreComplete`、`pDataMdl`、`MetaDataSize`、`pMetaData` | 恢复完成标记；要收回的内存与元数据 `[SDK: d3dkmddi.h:9912-9934]` |
| `DXGKARGCB_SAVEMEMORYFORHOTUPDATE` | `NumDataMemoryRanges`、`pDataMemoryRanges`、`pData`、`pMetaData` | 交给系统的内存范围（`DXGK_KSR_MEMORY_RANGE` 的高 24 位是页数）与元数据 `[SDK: d3dkmddi.h:9846-9869]` |

- 两个 DDI 的入参是 `hContext` 与各自的参数块 `[SDK: d3dkmddi.h:9907-9910、9942-9945]`。
- 头文件取自本机 WDK 包，构建也用同一个版本（`tools\build.ps1`）。
- 这一对 DDI 只在驱动参与热更新时被调用；本项目不需要它。

## GPU 内核驱动的状态

- GPU 内核驱动按 WDDM3_0 编译（缺省级别 30），接口版本宏 `DXGKDDI_INTERFACE_VERSION` 等于 `0xF003`（`driver/ddilevel.h`、`driver/ddi.c`）。
- `DRIVER_INITIALIZATION_DATA` 没有给这两个槽位赋值，两个槽位保持 `NULL`。不挂的 DDI 一律留 `NULL`。
- 因此现在的驱动不参与驱动热更新（`[推断]`）。不重启系统就换驱动，本项目未查到做法。

## 边界

- 普通的装包、升级与回退见[常驻安装与升级](../setup/resident/README.md)；那条路要重启。
- 不写显示驱动的初始化与 DDI 表选择，见[第一个口接管的参考](../../display/scanout/port0-takeover/reference.md)。
- 热更新之外的其他 WDDM 能力不在本模块，见[文档总入口](../../README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [固件随驱动库目录](firmware-store/README.md)（`INS-HU-FW`）：固件装进驱动库，缺省路径按服务键所在目录求得；保留 FirmwarePath 覆盖与旧路径退回。
- [用户态驱动按目录载入](umd-reload/README.md)（`INS-HU-UMD`）：转发 DLL 按自己所在目录的全路径载入实体，长寿命进程重建设备时用上新版。
- [热更新流程与检查](procedure/README.md)（`INS-HU-PROC`）：安装脚本去掉多余的设备重启、改正判重启的条件；板上检查脚本与回归判据。
<!-- docs-tree:end -->
