---
id: D3D-GAL-PANF
title: panfrost Windows 后端
paths:
  - mesa:src/gallium/drivers/panfrost/pan_device.c
  - mesa:src/gallium/drivers/panfrost/pan_device.h
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_bo.h
  - mesa:src/gallium/drivers/panfrost/pan_bo_cache_test.c
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_fence.c
  - mesa:src/gallium/drivers/panfrost/pan_fence.h
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_viewport_array.h
  - mesa:src/gallium/drivers/panfrost/pan_viewport_array_test.c
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/targets/d3d10umd/d3d10_panfrost.c
  - mesa:src/gallium/winsys/panfrost/drm/panfrost_drm_winsys.c
---
# panfrost Windows 后端

本模块是 mesa 的 panfrost Gallium 驱动在 Windows 上的移植层：设备由调用方交进来，命令经 kmod 的 Windows 后端提交，栅栏换成监视栅栏的值。

## 职责

- 打开设备：收下调用方建好的 kmod 设备，不打开 DRM 设备节点；所有权在调用时转入（`pan_device.c` 的 `panfrost_open_device`）。
- 建屏：屏从 kmod 设备建，选项与调试开关按上游；分配失败时连传进来的 kmod 设备一起销毁（`pan_screen.c` 的 `panfrost_create_screen`、`panfrost_drm_winsys.c` 的 `panfrost_wddm_screen_create`）。
- 架构档：只链 v10、v12、v13 三档命令流；v4～v9 的屏初始化入口在 Windows 不编（`pan_screen.c` 的架构分支）。
- 组：一个上下文一个组，组就是一个 WDDM 上下文；建组时把上游 `drm_panthor_group_create` 的字段换成 WDDM 参数（`pan_csf.c` 的 `csf_init_context`）。
- 一次提交：取 VM 栅栏快照 → GPU 侧等 → 提交 → GPU 侧信号 → 记点（`pan_csf.c` 的 `csf_submit_batch`）。
- 栅栏：`pipe_fence` 是上下文栅栏的值快照，持栅栏持有者的引用；信号量与按 NT 句柄导入的栅栏的句柄随快照放掉（`pan_fence.c` 的 `panfrost_fence_create`、`pan_fence.h`、`pan_fence_life.h`）。
- BO 查找：批里按下标查 BO 槽，不扫描整个句柄空间（`pan_device.h` 的 `pan_lookup_bo_by_slot`）。
- BO 缓存：按 2 的幂分桶复用 BO；取出前判 GPU 用完没有，过期淘汰只释放空闲块（`pan_bo.c` 的 `panfrost_bo_cache_fetch`）。
- 多层目标的清除：视图超过一个批能绑的 256 层时，把层范围分段，每段清一次（`pan_resource.c` 的 `panfrost_clear_render_target`、`panfrost_clear_depth_stencil`，`pan_context.c` 的 `panfrost_clear`）。
- 无 sync_file：能力位返回 false，取 fd 返回 -1，从 fd 建返回 NULL（`pan_screen.c` 的能力位、`pan_fence.c` 的 `panfrost_fence_get_fd`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 设备打开与建屏 | `D3D-GAL-PANF-DEV` | 收下 kmod 设备建屏，架构档只链 v10/12/13，关掉 sync_file 能力 | `pan_device.c` 的 `panfrost_open_device`、`pan_screen.c` 的 `panfrost_create_screen`、`panfrost_drm_winsys.c` 的 `panfrost_wddm_screen_create`、`d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen` |
| 组与 tiler heap | `D3D-GAL-PANF-GRP` | 建 WDDM 上下文当组，建 tiler heap，初始化与清理上下文 | `pan_csf.c` 的 `csf_init_context`（WDDM 钩子在 `pan_csf_wddm.c`）；`pan_csf_wddm.c` 的 `csf_wddm_group_create`、`csf_wddm_group_priority` |
| 一次提交 | `D3D-GAL-PANF-SUB` | 快照 → GPU 等 → 提交 → GPU 信号 → 记点，失败按提交收账 | `pan_csf.c` 的 `csf_submit_batch`、`csf_submit_collect_wait_ops`、`csf_wddm_submit_finish`、`csf_attach_sync_points` |
| 栅栏对象 | `D3D-GAL-PANF-FENCE` | `pipe_fence` 存 `{栅栏, 点}` 快照并持栅栏持有者的引用；排进 GPU 的等待与信号由上下文持到推过排入点加一 | `pan_fence.c` 的 `panfrost_fence_create`、`panfrost_fence_reference`，`pan_fence.h`、`pan_fence_life.h`、`pan_context.h` 的栅栏字段 |
| BO 槽与缓存 | `D3D-GAL-PANF-BOC` | 紧凑槽号查 BO，按 2 的幂分桶复用，判空闲、过期淘汰、计数与日志 | `pan_device.h` 的 `pan_lookup_bo_by_slot`，`pan_bo.c` 的 `panfrost_bo_cache_fetch`、`pan_bo.h` 的纯判定 |
| 多层目标的清除 | `D3D-GAL-PANF-CLR` | 清除的层范围按 256 层分段，整帧清除超过 256 层时逐附件清 | `pan_resource.c` 的 `panfrost_clear_render_target`、`panfrost_clear_depth_stencil`，`pan_context.c` 的 `panfrost_clear`，`pan_viewport_array.h` 的 `pan_layer_chunk` |
| 资源的映射、拷贝与布局查询 | `D3D-GAL-PANF-RES` | 映射按布局直接映射或经暂存资源，拷贝按 GPU 与 CPU 回退分档，布局查询按排出的布局给值 | `pan_resource.c` 的 `panfrost_ptr_map`、`panfrost_ptr_unmap`、`panfrost_resource_copy_region`、`panfrost_resource_get_param`，`pan_resource_access.h`、`pan_resource_layout.h` |

## 一次提交的顺序

1. 取本 VM 的时间线栅栏快照。失败时本次提交作废，不用 0 句柄去信号。
2. 扫描本批用到的 BO，把别的上下文尚未到点的读写点按上下文合并成等待集合。
3. 获取 VM 锁，取 VM 时间线的下一个点。
4. GPU 侧等：等待集合里的各上下文提交栅栏，再等一次分页点。
5. 提交命令流。
6. GPU 侧信号：VM 时间线到新点，本上下文的提交栅栏到点加一。
7. 解锁并记点，把 `{栅栏, 点}` 写进上下文；随后给本批的 BO 记一次本上下文的访问。

- 第 4～7 步的失败收账、锁的顺序与为什么这样排，见 [design.md](design.md)。
- 第 4、6 步的等待与信号由 kmod 的同步模块进内核，见 [同步](../../../umd-common/kmod-win/sync/README.md)。
- 第 5 步经 kmod 的任务提交模块，见 [任务提交](../../../umd-common/kmod-win/submission/README.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| Flush 的语义、栅栏等待、前端同步口 | [Flush 与等待](../flush-wait/README.md) |
| 复位状态的置位与向运行时上报 | [设备丢失](../device-lost/README.md) |
| 组、提交、组状态、tiler heap 的 WDDM 实现 | [任务提交](../../../umd-common/kmod-win/submission/README.md) |
| 栅栏原语、VM 时间线、BO 读写点、分页栅栏 | [同步](../../../umd-common/kmod-win/sync/README.md) |
| 显存分配、导入与 GPU 地址 | [设备与显存](../../../umd-common/kmod-win/device-memory/README.md) |
| 绘制、平铺、着色器编译 | 上游 mesa 的 panfrost，见 [mesa/README.md 第 7 节](../../../../mesa/README.md) |
| 内核侧的提交、调度与复位 | [GPU 内核驱动](../../../kmd/README.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 设备打开、关闭、BO 槽表 | `src/gallium/drivers/panfrost/pan_device.c`、`pan_device.h` |
| BO 缓存：取出与判空闲、过期与全部淘汰、计数与日志 | `src/gallium/drivers/panfrost/pan_bo.c`；纯判定 `pan_bo.h`；单测 `pan_bo_cache_test.c` |
| 屏的建立、能力位、架构档 | `src/gallium/drivers/panfrost/pan_screen.c` |
| 组与 tiler heap 的包装 | `src/gallium/drivers/panfrost/pan_csf.c` |
| 提交路径 | 同文件 `csf_submit_batch` 等函数 |
| 上下文与组的初始化、清理 | 同文件 `csf_init_context`、`csf_cleanup_context` |
| 栅栏对象 | `src/gallium/drivers/panfrost/pan_fence.c`、`pan_fence.h` |
| 清除的分段 | `src/gallium/drivers/panfrost/pan_resource.c`、`pan_context.c`；纯函数 `pan_viewport_array.h`；单测 `pan_viewport_array_test.c` |
| 上下文里的栅栏与点 | `src/gallium/drivers/panfrost/pan_context.h` |
| 建屏与拆屏的前端桥 | `src/gallium/targets/d3d10umd/d3d10_panfrost.c`、`src/gallium/winsys/panfrost/drm/panfrost_drm_winsys.c` |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：七个微模块的工作原理、提交的收账与锁顺序、上下文与组的对应、设计选择。
- [reference.md](reference.md)：BO 缓存的计数、日志行与开关，清除分段的日志行。
- [testing.md](testing.md)：开发板上的提交路径与 BO 缓存验证记录。
- [troubleshooting.md](troubleshooting.md)：表情面板首开缓慢的现象与原因。
