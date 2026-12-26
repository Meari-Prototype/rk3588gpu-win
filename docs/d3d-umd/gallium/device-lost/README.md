---
id: D3D-GAL-LOST
title: 设备丢失
paths:
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_job.c
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_map_fail.h
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/Query.cpp
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/SharedSync.cpp
---
# 设备丢失

本模块写驱动怎样知道 GPU 已经不可用、在哪些入口发现、怎样向运行时报告一次设备移除，以及丢失之后各入口的行为。

## 职责

- 判丢的三条路：提交失败后查组状态（`pan_csf.c` 的 `csf_check_ctx_state_and_reinit`）；等栅栏得到设备丢失（`pan_fence.c` 的 `panfrost_fence_finish`）；本设备的任一内核调用回 `STATUS_DEVICE_REMOVED`（`0xC00002B6`），kmod 后端把设备标成已移除，读复位状态时按未知复位报（`pan_wddm_kmod_util.c` 的 `pan_wddm_kmod_note_nt`、`pan_csf.c` 的 `get_device_reset_status`）。第三条是因为停设备后栅栏可能既不到点也不饱和，前两条都等不到。
- CPU 等待不挂死：设备已移除就不等；等待按 100 ms 分段，段到点复查栅栏，再用一个只读的 Escape 问设备在不在（`pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_cpu`）。
- 复位状态：四种取值：无复位、本上下文有罪、无罪、未知；读取时清零（`pan_csf.c` 的 `get_device_reset_status`）。
- 检查点：统一入口，可选先查一次最后提交点的栅栏，再读复位状态（`State.h` 的检查点）。
- 上报：第一次发现时经 `pfnSetErrorCb` 上报 `D3DDDIERR_DEVICEREMOVED`，粘滞位保证只上报一次（`State.h` 的检查点）。
- 丢失后不再提交：上下文已丢失时建批、打包、发绘制状态、提交都早退（`pan_csf_wddm.c` 的 `csf_ctx_is_lost`）。
- 组故障后重建：先清理再初始化；重建失败就把上下文标成已丢失（`pan_context.c` 的 `panfrost_context_reinit`）。

## 检查点

| 入口 | 什么时候查 |
|---|---|
| Flush | 每次；先提交，再查一次最后提交点的栅栏 |
| Present | 交帧之后 |
| 查询取结果 | 冲过且结果已完成时 |
| 资源映射 | 会等 GPU 的映射（暂存资源的读、写、读写） |
| 共享资源的屏障 | 屏障返回设备丢失时 |

- 为什么有的检查点要额外查一次栅栏，见 [design.md](design.md)。
- 复位状态的两个来源与取值映射见 [reference.md](reference.md)。

## 丢失之后

| 入口 | 行为 |
|---|---|
| Flush | 不再提交，只做检查 |
| DestroyDevice | 不再冲批，正常拆屏 |
| Present | 返回 `D3DDDIERR_DEVICEREMOVED` |
| 查询取结果 | 按已完成返回，免得应用轮询不停 |
| 资源映射 | 按原样提供映射，内容不保证 |
| 资源映射失败（无法创建暂存资源、无法映射到 CPU） | 返回 NULL，不断言；每个原因写一行原因；前端按设备丢失上报 |
| 上下文清理 | 等栅栏失败也继续拆；设备已移除时不等 |
| CPU 等待（BO、上下文栅栏、共享屏障） | 设备已移除就回 `-ENODEV`，不进内核；等待途中移除的，约 0.1 秒内返回 |
| 建 BO | 不等缓存里忙的块；分配回移除就回 NULL。建批失败时这次绘制跳过 |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 复位的执行、引擎重启、TDR 的阶段 | [GPU 内核驱动](../../../kmd/recovery/README.md)、[TDR 与引擎复位](../../../external/dxgkrnl/tdr.md) |
| 栅栏的取值与等待 | [Flush 与等待](../flush-wait/README.md) |
| 提交的顺序与失败收账 | [panfrost Windows 后端](../panfrost-win/README.md) |
| 交帧路线与交帧回调的错误码 | [flip 与合成交换链](../../present/flip-swapchain/README.md) |
| 运行时对错误码的许可 | [platform.md](platform.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 复位状态的置位与读取 | `src/gallium/drivers/panfrost/pan_csf.c` |
| 设备移除标志、主动问设备 | `src/panfrost/lib/kmod/pan_wddm_kmod_util.c`（宏 `PAN_WDDM_CALL` 在 `pan_wddm_kmod_priv.h`） |
| CPU 等待的分段与复查 | `src/panfrost/lib/kmod/pan_wddm_fence.c` |
| 建 BO 时不等、建批失败的空指针 | `src/gallium/drivers/panfrost/pan_bo.c`、`pan_job.c` |
| 上下文重建与失败路径 | `src/gallium/drivers/panfrost/pan_context.c` |
| 资源映射失败的清理与原因行 | `src/gallium/drivers/panfrost/pan_resource.c` 的 `panfrost_ptr_map_fail`、`pan_resource_map_fail.h` |
| 检查点与上报 | `src/gallium/frontends/d3d10umd/State.h` |
| 各入口的检查点 | `Device.cpp`、`DxgiFns.cpp`、`Query.cpp`、`Resource.cpp`、`SharedSync.cpp` |
| 故障注入的触发点 | `src/gallium/drivers/panfrost/pan_csf.c`、`pan_context.c` |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`；后一行的前端文件在 `src/gallium/frontends/d3d10umd/`（`SharedSync.cpp` 在其中的 `common/`，其余在目录本身）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：检测链、为什么加粘滞位、检查点为什么补查栅栏、重建失败的处理、映射失败的处理、设计选择。
- [reference.md](reference.md)：复位状态取值、日志行（含映射失败的原因行）、故障注入开关。
- [platform.md](platform.md)：D3D 运行时、dwm 与监视栅栏一侧的规则。
- [testing.md](testing.md)：单元测试与开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：重启设备或超时恢复后外壳不重画的判法、候选路径与绕法；原地升级与重启设备时长寿命进程停止响应的转储结论与读转储的命令；设备被移除后映射纹理时资源管理器断言退出的原因与判法。
