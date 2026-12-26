---
id: D3D-RES-SHR
title: 跨进程共享资源
paths:
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyResource_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/common/SharedSync.h
  - mesa:src/gallium/frontends/d3d10umd/common/SharedSync.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/SharedSync_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/SharedDesc.h
  - mesa:src/gallium/frontends/d3d10umd/common/SharedDesc_test.cpp
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_bo.c
  - mesa:src/gallium/include/frontend/winsys_handle.h
  - driver/rk3588gpu_wddm.h
---
# 跨进程共享资源

让一个进程建的表面被另一个进程打开并读写。

## 职责

- 负责：让共享、呈现与主表面资源采用前端自建分配这条路，写两级私有数据。
- 负责：把运行时给的分配与私有数据还原成 gallium 资源，并按不可信输入校验打开参数。
- 负责：CPU 访问共享资源前，在本上下文上排一次时间线屏障。
- 负责：按导入时记下的归属决定最后一次放做什么。
- 不负责：应用怎么取句柄、跨进程传值与在本进程打开分配，都由 D3D 运行时做，见 [D3D 运行时](../../../external/d3d-runtime/README.md)。
- 不负责：非共享资源的创建、映射、上传与拷贝，归[资源与上传](../resources-upload/README.md)（`D3D-RES-UPLD`）。
- 不负责：显存分配、导入、`Lock2` 与 `Unlock2` 的实现，归[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）。
- 不负责：呈现时把分配交给内核，归[flip 与合成交换链](../../present/flip-swapchain/README.md)（`D3D-PRES-FLIP`）。
- 不负责：设备移除后向运行时的上报，归[设备丢失](../../gallium/device-lost/README.md)（`D3D-GAL-LOST`）。
- 不负责：键控互斥。驱动不实现 keyed mutex，前端的 `D3DKMT*KeyedMutex` 入口是空实现，返回 `STATUS_NOT_IMPLEMENTED`，互斥由运行时与系统做。

应用侧的旧式全局句柄与 NT 句柄在 DDI 里没有区别：两种都由运行时换成已打开的分配再调 `OpenResource`，驱动只按 `MiscFlags` 的 `SHARED` 位判，不分支，见 [reference.md](reference.md) 的接口一节。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 建共享资源 | `D3D-RES-SHR-CREAT` | 自建 KMT 分配，写两级私有数据，再导入成 gallium 资源；带共享标志、驱动做不到的组合按 DDI 交 `E_OUTOFMEMORY` 并写原因；可显示的二维资源缺省按 AFBC 建（有关闭开关） | `Resource.cpp` 的 `CreateSharedResource`、`AfbcPrimaryPlanFor`、`CreateResource` 的分流判据；`UmdPolicy.h` 的 `SharedAllocPlanFor`、`SharedRejectFor`、`FormatScanoutOkFor`；`AfbcPrimary.h`；`driver/rk3588gpu_wddm.h` 的 `RKG_SURF_PRIV`、`RKG_ALLOC_PRIV2` |
| 打开与校验 | `D3D-RES-SHR-OPEN` | 还原资源描述，借来分配导入，逐字段核私有数据；AFBC 的修饰符、行距与总长由前端核 | `Resource.cpp` 的 `OpenResource`；`AfbcPrimary.h` 的 `OpenCheckFor`；`pan_wddm_kmod.c` 的 `wddm_shared_alloc_priv`、`wddm_shared_priv_check`、`pan_wddm_kmod_bo_import_shared_nt_handle` |
| 跨进程同步 | `D3D-RES-SHR-SYNC` | 按资源实际的共享属性判要不要同步；CPU 访问跨进程共享资源前排上下文时间线屏障；`DONOTWAIT` 轮询复用未到点的信号包；交帧前记诊断 | `SharedSync.h` 的 `SharedSyncCrossProcess`、`SharedSyncNeeded`、`SharedSyncNowaitBusy`、`SharedSyncAccessAllowed`、`PointsBehind`、`NowaitBarrier`、`NowaitPoll`；`SharedSync.cpp` 的 `SharedSyncBeforeCpuAccess`、`PresentSyncBeforePresentCb`；`State.h` 的 `Device::nowait` |
| 释放与归属 | `D3D-RES-SHR-OWN` | 按 `wddm_owned` 决定最后一次放；同一进程打开自己建的分配时按分配句柄记引用、打开时认自有，创建方先销毁时由 kmod 交还归属（最后一次放只 `Unlock2`）；销毁前先 flush | `Resource.cpp` 的 `DestroyResource`、`CreateSharedResource`、`OpenResource`；`SharedDesc.h` 的 `OwnHandles`、`OwnOfOpen`、`OwnReleaseOf`；`pan_kmod.c` 的 `pan_kmod_bo_import_wddm`、`bo_import_wddm_locked`；`pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_note_import`、`pan_wddm_kmod_dev_forget_rt_resource`、`wddm_bo_free`、`wddm_close_opened_resource`、`wddm_close_shared_sync` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 非共享资源的创建、映射、上传、拷贝 | [资源与上传](../resources-upload/README.md)（`D3D-RES-UPLD`） |
| 显存分配、导入、`Lock2` 与 `Unlock2` 的实现 | [设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`） |
| 呈现时把分配交给内核 | [flip 与合成交换链](../../present/flip-swapchain/README.md)（`D3D-PRES-FLIP`） |
| 设备移除后向运行时上报 | [设备丢失](../../gallium/device-lost/README.md)（`D3D-GAL-LOST`） |
| 格式的翻译与能力问答 | [格式能力](../formats/README.md)（`D3D-RES-FMT`） |
| 多重采样与解析 | [多重采样](../../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`） |

## 代码位置

| 层 | 文件与函数 |
|---|---|
| 建共享资源 | `src/gallium/frontends/d3d10umd/Resource.cpp` 的 `CreateSharedResource` |
| 分流判据 | 同文件的 `CreateResource` |
| 不可共享组合的回错判定 | 同目录 `UmdPolicy.h` 的 `SharedRejectFor`、`SharedRejectText`（单测 `UmdPolicyResource_test.cpp` 第 28 节） |
| 打开 | 同文件的 `OpenResource` |
| 销毁 | 同文件的 `DestroyResource` |
| 资源对象字段 | 同目录 `State.h` 的 `Resource`：`shared`、`hRTResource`、`hAllocation`、`cpu_invisible` |
| 屏障的纯逻辑 | 同目录 `SharedSync.h`（`SharedSync*` 与 `Nowait*` 两组） |
| 屏障与生产端诊断 | 同目录 `SharedSync.cpp` |
| 屏障单测 | 同目录 `SharedSync_test.cpp` |
| 共享句柄的引用与归属（纯逻辑与单测） | 同目录 `SharedDesc.h`、`SharedDesc_test.cpp` |
| 导入 WDDM 分配 | `src/gallium/drivers/panfrost/pan_resource.c` 的 `panfrost_resource_from_handle`；`pan_bo_wddm.c` 的 `panfrost_bo_import_wddm`；`src/panfrost/lib/kmod/pan_wddm_bo.c` 的 `pan_kmod_bo_import_wddm` |
| 句柄类型与字段 | `src/gallium/include/frontend/winsys_handle.h` |
| 两级私有数据 | 主仓库 `driver/rk3588gpu_wddm.h` 的 `RKG_SURF_PRIV`、`RKG_ALLOC_PRIV2` |

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D3D-LOAD`）
被依赖：[OpenCL 功能与互操作](../../../compute/opencl-features/README.md)（`CMP-FEAT`）、[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[呈现与 DXGI](../../present/README.md)（`D3D-PRES`）、[可读写资源](../../../d3d11/uav/README.md)（`D11-UAV`）、[资源共享与互操作](../../../d3d12/sharing/README.md)（`D12-SHR`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四个微模块的流程与校验、归属规则、已知限制与设计选择。
- [reference.md](reference.md)：两种句柄的接口、入口一览、返回码、日志行、开关、资源对象字段。
- [platform.md](platform.md)：D3D 运行时、dwm 与应用、Mali-G610 的规则。
- [testing.md](testing.md)：单测与开发板验证记录。
