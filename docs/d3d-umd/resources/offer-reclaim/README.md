---
id: D3D-RES-OFFER
title: 显存让出与收回
paths:
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DxgiOffer.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DxgiOffer_test.cpp
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm_offer.c
  - mesa:src/gallium/drivers/panfrost/pan_resource.h
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - mesa:src/gallium/drivers/panfrost/pan_bo.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_offer.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_paging_test.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_offer_test.c
---
# 显存让出与收回

把暂时不用的显存分配让出给 VidMm，使用前收回，并把内容是否已被丢弃报告给运行时。

## 职责

- 负责：应答运行时的 `pfnOfferResources` 与 `pfnReclaimResources`，把资源背后的分配让出或收回。
- 负责：收回时把每个资源的结果报告给运行时：内容完好、已丢弃，或未提交。
- 负责：内容已丢弃时，让 gallium 层把资源当作没有有效内容，不回读旧内容。
- 负责：panfrost BO 缓存里闲置的 BO，放入缓存时让出、取出时收回。
- 负责：向 VidMm 发让出与收回的请求，参数检查与返回码折算。
- 不负责：报哪个 D3D DDI 接口版本与功能等级，归[设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`）。
- 不负责：分页操作的应答（驱逐、换入、`DISCARD_CONTENT`），归 [GPU 页表与分页操作](../../../kmd/memory/page-tables/README.md)与[可扫描内存段](../../../kmd/memory/scanout-segment/README.md)。
- 不负责：资源的创建、映射与上传，归[资源与上传](../resources-upload/README.md)（`D3D-RES-UPLD`）。
- 不负责：共享资源的打开与键控互斥，归[跨进程共享资源](../shared-resources/README.md)（`D3D-RES-SHR`）。
- 不负责：显存何时丢弃、丢弃多少，由系统的 VidMm 决定。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 传输层 | `D3D-RES-OFFER-XPORT` | 把让出与收回交给 VidMm，检查参数并折算返回码 | `pan_wddm_xport_d3dddi.c` 的 `rt_offer_allocations`、`rt_reclaim_allocations`、`rt_hr_to_nt`；`pan_wddm_xport_kmt.c` 的两个直通入口 |
| BO 级的让出与收回 | `D3D-RES-OFFER-BO` | 解除 CPU 映射后让出一块 BO，收回时合并分页 fence；D3D12 的应用级让出已由运行时处理时只更新 BO 状态 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_offer`、`pan_wddm_kmod_bo_reclaim`、`pan_wddm_kmod_bo_mark_offered`、`pan_wddm_kmod_bo_mark_reclaimed`、`wddm_bo_drop_cpu_map_locked`、`wddm_vm_record_paging_fence`；`pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit` |
| BO 缓存的可驱逐钩子 | `D3D-RES-OFFER-CACHE` | 闲置 BO 按阈值让出，取出时收回，结果决定这块 BO 能不能用 | `pan_wddm_kmod.c` 的 `wddm_bo_make_evictable`、`wddm_bo_make_unevictable`、`pan_wddm_kmod_offer_min_bytes`；`pan_bo.c` 的 `panfrost_bo_cache_put`、`panfrost_bo_cache_fetch` |
| 资源的让出与收回 | `D3D-RES-OFFER-RSRC` | 收集一个资源的全部 BO 逐个让出，丢弃时清有效标记 | `pan_resource_wddm_offer.c` 的 `panfrost_resource_offer`、`panfrost_resource_reclaim`、`panfrost_resource_bo_count`；`pan_resource.h` 的 `pan_resource_collect_bos`、`pan_resource_offer_bos`、`pan_resource_reclaim_rsrc`、`pan_resource_discard_contents_all` |
| DXGI 入口的让出与收回 | `D3D-RES-OFFER-DXGI` | 按句柄找资源，逐项回填丢弃结果 | `DxgiFns.cpp` 的 `_OfferResources`、`_ReclaimResources`；`DxgiOffer.h` 的 `PriorityAccepted`、`OfferAll`、`ReclaimAll` |

## 现状

五个微模块都已接上：传输层与 BO 级、BO 缓存钩子、资源级、DXGI 1.2 表的两个入口。各层的流程与条件见 [design.md](design.md)。

- 运行时报 D3D11.1 接口时给的 DXGI 1.2 表里填了 `pfnOfferResources` 与 `pfnReclaimResources`；1.5 与 1.6.1 表的 `pfnOfferResources1`、`pfnReclaimResources1` 也按表版本填好。板上的运行时给的是 1.2 表，`IDXGIDevice4` 的两个 `…1` 接口落到 1.2 表的两个入口。
- PanVK 不调 BO 缓存的可驱逐钩子，Vulkan 一侧没有让出与收回。
- D3D12 的 `pfnOfferResources` 与 `pfnReclaimResources` 直调运行时的核心层回调，只经 `pan_wddm_kmod_bo_mark_offered` 与 `pan_wddm_kmod_bo_mark_reclaimed` 更新 BO 状态：丢 `Lock2` 映射与已让出位，不经传输再调一次内核，收回的栅栏也不记进 VM 的分页点（[D3D12 的让出与收回](../../../d3d12/memory/offer-reclaim/README.md)）。
- 应用级让出的开发板结果见 [testing.md](testing.md) 的验证记录。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 报哪个 D3D DDI 接口版本、功能等级 | [设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`） |
| 分页操作的应答：驱逐、换入、`DISCARD_CONTENT` | [GPU 页表与分页操作](../../../kmd/memory/page-tables/README.md)、[可扫描内存段](../../../kmd/memory/scanout-segment/README.md) |
| 资源的创建、映射、上传 | [资源与上传](../resources-upload/README.md)（`D3D-RES-UPLD`） |
| 共享资源的打开与键控互斥 | [跨进程共享资源](../shared-resources/README.md)（`D3D-RES-SHR`） |
| 何时丢弃、丢弃多少 | 系统的 VidMm，行为见 [dxgkrnl 的"让出与收回"](../../../external/dxgkrnl/paging-segments.md#让出与收回) |

## 代码位置

| 层 | 文件与函数 |
|---|---|
| DXGI DDI 入口 | `src/gallium/frontends/d3d10umd/DxgiFns.cpp` 的 `_OfferResources`、`_ReclaimResources`；纯逻辑 `src/gallium/frontends/d3d10umd/d3d11/DxgiOffer.h` 的 `PriorityAccepted`、`OfferAll`、`ReclaimAll`；填表 `src/gallium/frontends/d3d10umd/Device.cpp` 的 DXGI 1.2 表分支；单测 `DxgiOffer_test.cpp` |
| 资源到 BO | `src/gallium/drivers/panfrost/pan_resource_wddm_offer.c` 的 `panfrost_resource_offer`、`panfrost_resource_reclaim`、`panfrost_resource_bo_count`；`src/gallium/drivers/panfrost/pan_resource.h` 的 `pan_resource_collect_bos`、`pan_resource_offer_bos`、`pan_resource_reclaim_rsrc`、`pan_resource_discard_contents`、`pan_resource_discard_contents_all`、`pan_resource_bo_slot_name`；资源字段 `bo`、`separate_stencil`、`shadow_image`、`afbcp` 与 `valid`、`valid_buffer_range` |
| BO 缓存 | `src/gallium/drivers/panfrost/pan_bo.c` 的 `panfrost_bo_cache_put`（放入前清 CPU 指针并让出）、`panfrost_bo_cache_fetch`（先判忙与有界等待、再收回、失败就释放并继续找）、`panfrost_bo_cache_evict_stale_bos`、`panfrost_bo_cache_evict_all`；取出与淘汰的判定在 `src/gallium/drivers/panfrost/pan_bo.h` |
| BO 级让出与收回 | `src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `wddm_bo_drop_cpu_map_locked`（丢 `Lock2` 映射）、`pan_wddm_kmod_bo_offer`（让出）、`pan_wddm_kmod_bo_reclaim`（收回）、`pan_wddm_kmod_bo_mark_offered` 与 `pan_wddm_kmod_bo_mark_reclaimed`（让出与收回已在别处做过时只改状态）、`wddm_vm_record_paging_fence`、`pan_wddm_kmod_vm_paging_point`、`pan_wddm_kmod_note_offered_ref`、`pan_wddm_kmod_offered_submit_refused`；对外入口在 `pan_wddm_kmod.h`；提交拒绝在 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit`；挂点声明在 `pan_wddm_kmod_priv.h` |
| BO 缓存的可驱逐钩子 | `src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `wddm_bo_make_evictable`（阈值加让出）、`wddm_bo_make_unevictable`（收回，结果决定这块 BO 能不能用）、`pan_wddm_kmod_offer_min_bytes`（阈值环境变量）、`wddm_offer_min_bytes_not_a_size`（不是数字的处理）、`pan_wddm_kmod_offer_stats_get`（计数器快照）、`wddm_offer_stats_log_total`（销毁时的七项总数）；两个钩子挂在 `pan_wddm_kmod_ops` 上，声明在 `pan_wddm_kmod.h` |
| BO 与分页 fence | `src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo` 上的 `resident`、`cpu_map`、`offered`，VM 上的 `paging_pending` |
| 传输层 | `src/panfrost/lib/kmod/pan_wddm_xport.h` 的两个入口；回调传输 `pan_wddm_xport_d3dddi.c` 的 `rt_offer_allocations`、`rt_reclaim_allocations`、`rt_reclaim_check_results`、`rt_reclaim_bools_to_results`、`rt_hr_to_nt`；KMT 传输 `pan_wddm_xport_kmt.c` 的 `kmt_offer_allocations`、`kmt_reclaim_allocations` |
| 传输层单测 | `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi_test.c`：优先级、结果、折算、pending、新旧回调退路 |
| BO 级单测 | `src/panfrost/lib/kmod/pan_wddm_kmod_paging_test.c` 第 13 组：丢映射、重复让出、映射中让出、分页 fence、pending、丢弃、提交拒绝；第 17 组：只改状态的两个入口（丢映射、重复让出、提交拒绝、收回不记分页点） |
| 资源级单测 | `src/gallium/drivers/panfrost/pan_resource_offer_test.c`：收集 BO、让出顺序、优先级越界、收回结果与有效标记、带模板与 AFBC-P 的资源 |
| DXGI 入口单测 | `src/gallium/frontends/d3d10umd/d3d11/DxgiOffer_test.cpp`：优先级、板上原值、多个资源、一块被拒、句柄找不到、轮换过身份、收回的 `pDiscarded` 回填 |
| BO 缓存钩子单测 | `src/panfrost/lib/kmod/pan_wddm_kmod_paging_test.c` 第 14 组：阈值解析、阈值以下与阈值 0 不让出、丢弃后 BO 仍可用、三态收回、pending 不释放、让出被拒后仍可用、真失败时 BO 被释放 |
| CreateDevice 的回调日志 | `src/gallium/frontends/d3d10umd/Device.cpp` 的 `CreateDevice`：列出五个让出与收回回调的有无 |

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D3D-LOAD`）
被依赖：[OpenCL 功能与互操作](../../../compute/opencl-features/README.md)（`CMP-FEAT`）、[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[呈现与 DXGI](../../present/README.md)（`D3D-PRES`）、[可读写资源](../../../d3d11/uav/README.md)（`D11-UAV`）、[资源共享与互操作](../../../d3d12/sharing/README.md)（`D12-SHR`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：五个微模块的分工、流程与要守的系统规则，设计选择表。
- [reference.md](reference.md)：VidMm 与 DXGI 的接口入口、DXGI 1.5 表的状态、日志行、开关、计数器。
- [testing.md](testing.md)：四层单测与开发板上的让出、收回验证记录。
- [troubleshooting.md](troubleshooting.md)：让出被拒、收回失败、提交被拒的现象与处理。
