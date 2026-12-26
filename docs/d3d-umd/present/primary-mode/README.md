---
id: D3D-PRES-PRIM
title: 主表面与切换显示模式
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPresent.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
---
# 主表面与切换显示模式

本模块认出系统交来的主表面，给它的分配打上可扫描标记。切换显示模式时，它把这份分配交给运行时。显示模式本身由显示输出一侧决定，本模块不改分辨率、不改刷新率。

## 职责

| 项 | 做什么 |
|---|---|
| 认可扫描主表面 | 建资源带主表面描述、描述标志里没有 `DXGI_DDI_PRIMARY_INDIRECT`、资源不是共享资源（`UmdPolicy.h` 的 `SharedAllocPlanFor` 归入 `SHARED_ALLOC_PRIMARY` 类） |
| 标记分配 | 分配私有数据打 `RKG_ALLOC_PRIV_F_SCANOUT`；分配信息置 `Flags.Primary` 与 `VidPnSourceId`（`Resource.cpp`） |
| 切换显示模式 | 取资源的 KMT 分配句柄填 `D3DDDICB_SETDISPLAYMODE`，调 `pfnSetDisplayModeCb`，原样回它的返回值（`_SetDisplayMode`） |
| 条件不具备 | 回错，记一行带原因、返回码、资源与子资源号 |

- 主表面与共享资源共用 `CreateSharedResource` 这条自建分配的路。建资源时怎样分流归[跨进程共享资源](../../resources/shared-resources/README.md)，这里不重复。
- 共享的可显示缓冲不当主表面建：dxgkrnl 拒绝共享分配带 Primary 位，这类资源改走可显示分配。见 [design.md](design.md)。
- 间接主表面不标记，它的帧照旧经 `pfnPresentCb` 交给系统合成，见[flip 与合成交换链](../flip-swapchain/README.md)。
- 三个标记各给一方看：`F_SCANOUT` 给内核驱动定段，`Flags.Primary` 与 `VidPnSourceId` 给运行时。见 [design.md](design.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 建资源时选分配路径、两份私有数据的布局 | [跨进程共享资源](../../resources/shared-resources/README.md) |
| 间接主表面与交换链的呈现、缓冲身份轮换 | [flip 与合成交换链](../flip-swapchain/README.md) |
| 分配落在第几段 | [分配与段](../../../kmd/memory/allocations/README.md) |
| 系统把主表面地址写进扫描寄存器 | [翻页](../../../display/scanout/flip/README.md) |
| 运行时在什么条件下跳过这次切换 | [翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md#源的活动状态与扫描地址的写入) |
| 桌面合成与谁换主表面 | dwm，见 [dwm 与应用](../../../external/apps-dwm/README.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 主表面判定纯函数 | `UmdPolicy.h` 的 `SharedAllocPlanFor` |
| 标记分配与主表面日志 | `Resource.cpp` 的 `CreateSharedResource` |
| `_SetDisplayMode` 与失败出口 | `DxgiFns.cpp` 的 `_SetDisplayMode`、`SetDisplayModeFail` |
| DXGI 函数表里登记这一项 | `Device.cpp` 的 `CreateDevice` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 依赖与被依赖

- 依赖：运行时的 `pfnAllocateCb` 与 `pfnSetDisplayModeCb`（`Resource.cpp`、`DxgiFns.cpp`）；panfrost 的 `resource_from_handle`（`Resource.cpp`）；判定函数 `SharedAllocPlanFor`（`UmdPolicy.h`）。
- 被依赖：[跨进程共享资源](../../resources/shared-resources/README.md)建的分配由本模块打主表面标记；[flip 与合成交换链](../flip-swapchain/README.md)交帧要求资源有分配句柄，走主表面这条路的资源满足这一条。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `SetDisplayMode FAILED #n: resource has no KMT allocation (not on the shared/primary path) -> hr=0x887b0002` | 资源没走分配路径，没有分配句柄 | 看同一进程建资源时的 `CreateResource #n: shared/primary falls back to device alloc: …` 行里的 `mip`、`array`、`samples`、`sw` | 主表面改成单 mip、单 array、无多重采样的 2D 纹理；软件档换硬件档 |
| `SetDisplayMode FAILED #n: sub-resource index != 0 (one allocation per resource) -> hr=0x887b0002` | 运行时要求切换子资源 1 或更高 | 看行里的 `sub=` | 本驱动一个资源一个分配，只有子资源 0 可切；这类请求没有对应的句柄 |
| `SetDisplayMode FAILED #n: no pfnSetDisplayModeCb -> hr=0x887b0002` | 运行时没给这个回调 | 看同一次 `CreateDevice` 的日志 | 这是运行时的配置问题，驱动侧无可改 |
| `SetDisplayMode FAILED #n: pfnSetDisplayModeCb hr=0x…` 反复出现 | 运行时拒了这次切换 | 看行里的 `hAllocation` 与 `hr` | 按 `hr` 查运行时；同时看内核有没有对应的 `DescribeAllocation` 失败 |
| 日志有 `CreateSharedResource … scanout primary` 与 `SetDisplayMode ok`，桌面仍黑 | 主表面建好、切换也成功，但系统没把它交给扫描：源不处于活动状态 | 看内核日志有没有 `SetVidPnSourceAddress`；看 `gpudiag disp` 的 `flip` 计数 | 驱动侧没有可改的活动字节，按[内核侧主表面的排障](../../../display/present/primary/troubleshooting.md)查 |

## 本目录的文件

- [design.md](design.md)：判定、三个标记、切换的步骤、设计选择与没实现的部分。
- [reference.md](reference.md)：日志行、返回码与开关。
- [platform.md](platform.md)：D3D 运行时、dwm 与 Mali-G610 一侧的规则。
- [testing.md](testing.md)：单元测试与开发板验证记录。
