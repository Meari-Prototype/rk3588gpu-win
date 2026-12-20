---
id: D11-OPT
title: 可选能力
paths: []
---
# 可选能力

本中模块收 12 个小模块，各实现一项可选能力并报告对应的能力位，按五组看：

1. 接口表：[WDDM 1.3 接口表](ddi-1-3/README.md)（`D11-OPT-DDI13`）与[WDDM 2.x 接口表](ddi-2-x/README.md)（`D11-OPT-DDI2X`），在 D3D11.1 接口（`D3D-LOAD-D111`）已有的函数表之上扩展。
2. 内存与映射：[统一内存与默认资源映射](uma-map-default/README.md)（`D11-OPT-UMA`）。
3. 着色器与采样：[着色器写模板参考值](stencil-ref/README.md)（`D11-OPT-SREF`）、[有类型 UAV 读的附加格式](typed-uav-load/README.md)（`D11-OPT-TUAV`）、[任意阶段写视口与渲染目标下标](vp-rt-index/README.md)（`D11-OPT-VPRT`）、[最小值与最大值过滤](minmax-filter/README.md)（`D11-OPT-MMF`）、[运行时着色器缓存](shader-cache/README.md)（`D11-OPT-CACHE`）。
4. 平铺资源：[平铺池与平铺资源](tiled-objects/README.md)（`D11-OPT-TILE`）、[平铺映射与拷贝](tile-mapping/README.md)（`D11-OPT-TMAP`）、[平铺资源的 GPU 地址更新](tile-gpuva/README.md)（`D11-OPT-TGVA`）。三者按资源创建、映射更新、GPU 地址更新三层配合。
5. 线程与命令列表：[驱动命令列表与并发创建](threading/README.md)（`D11-OPT-THRD`），报 `DriverConcurrentCreates` 与 `DriverCommandLists`，立即上下文的入口经设备锁，延迟上下文与命令列表由驱动建立和重放。

除平铺资源的三个小模块外，其余小模块相互独立。

## 验证

- 探针：`fl11probe -opt` 的十一项核对可选能力字段、默认资源映射、模板参考值、有类型 UAV 读、多视口与分层渲染；`fl11probe -tile` 的十一项核对平铺资源的块形状、映射、复制、别名、池调整、mip 生成、多重采样、绘制与 UAV 写入、屏障；`fl11probe -thrd` 的十二项核对线程能力的两个字段、延迟上下文的绘制与状态恢复、映射、嵌套、查询、回收、多线程录制与并发创建。三组都可与 `-fl 11_1` 一起运行，全部离屏。
- 回归：`tools/run-stage2-t4b.ps1` 的 `T4b-2p` 开关开的一轮加 `fl11probe -opt -fl 11_1`，判末行 `RESULT` 的 `fail=0` 与 `fl=11_1`，SKIP 只许 `opt_vprt_ds`；`tools/board/d11-opt-regress.ps1` 在开发板上一次运行完本中模块的完整回归（`-opt -tile` 与 `-rep -fmt -f111` 三架构、`-cs -uav -sm5 -pipe`、`d3d11probe`、`kmtsmoke -UpdateVa`、dwm 与内核日志），判据见[回归脚本与判据](../validation/regression/README.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| D3D11.0、11.1 驱动接口与 DXGI 1.2、1.3 函数表的填报 | [D3D11.1 接口](../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`） |
| 可读写资源的逐格式能力位 | [可读写资源 › 格式能力位](../uav/format-caps/README.md)（`D11-UAV-FMT`） |

## 下级模块

<!-- docs-tree:begin -->
- [WDDM 1.3 接口表](ddi-1-3/README.md)（`D11-OPT-DDI13`）：报 WDDM 1.3 一档的 166 项函数表。
- [WDDM 2.x 接口表](ddi-2-x/README.md)（`D11-OPT-DDI2X`）：报到 WDDM 2.6 的函数表与新能力类型的应答。
- [统一内存与默认资源映射](uma-map-default/README.md)（`D11-OPT-UMA`）：报统一内存；允许映射带 CPU 访问标志的默认资源。
- [着色器写模板参考值](stencil-ref/README.md)（`D11-OPT-SREF`）：翻译模板参考值输出，报对应能力位。
- [有类型 UAV 读的附加格式](typed-uav-load/README.md)（`D11-OPT-TUAV`）：报附加格式的有类型 UAV 读。
- [任意阶段写视口与渲染目标下标](vp-rt-index/README.md)（`D11-OPT-VPRT`）：顶点与域着色器写这两个下标。gallium panfrost 没有多视口与分层渲染，一并补上。
- [最小值与最大值过滤](minmax-filter/README.md)（`D11-OPT-MMF`）：采样器的最小、最大归约。运行时只在平铺 Tier 2 以上放行这项能力，硬件做不到 Tier 2，如实不报告。
- [运行时着色器缓存](shader-cache/README.md)（`D11-OPT-CACHE`）：着色器缓存能力与缓存会话入口。
- [平铺池与平铺资源](tiled-objects/README.md)（`D11-OPT-TILE`）：平铺资源 Tier 1 的平铺池与 64 KiB 标准块布局。
- [平铺映射与拷贝](tile-mapping/README.md)（`D11-OPT-TMAP`）：平铺映射的更新、拷贝，平铺数据的拷贝与更新，平铺池大小与屏障。
- [平铺资源的 GPU 地址更新](tile-gpuva/README.md)（`D11-OPT-TGVA`）：经运行时回调更新 GPU 地址；GPU 内核驱动侧的做法等内核调研定。
- [驱动命令列表与并发创建](threading/README.md)（`D11-OPT-THRD`）：报 DriverConcurrentCreates 与 DriverCommandLists，延迟上下文不再由运行时模拟。
<!-- docs-tree:end -->
