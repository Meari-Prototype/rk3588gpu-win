---
id: D12-SHR-ON12
title: D3D11On12 与 D3D9On12 适配
paths:
  - mesa:src/panfrost/d3d12/d3d12_shared_rules.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_shared_desc.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa/tests/d3d12probe/d3d12probe_on12.h
---
# D3D11On12 与 D3D9On12 适配

映射层建的共享资源与原生 D3D11 建的共享资源互相打开；兼容标志只在运行时一侧，绑定位按参考实现换算。

## 职责

- 负责：记录映射层建共享资源时经 D3D12 DDI 交下来的样子：驱动收到的只有堆描述与资源描述，没有兼容标志。
- 负责：头部与描述块里的绑定位换算：D3D12 资源在 D3D11 一侧可能用到的每一位都要容纳。
- 负责：记录两个方向的打开：映射层建、原生 D3D11 打开；原生 D3D11 建、映射层打开。
- 不负责：映射层自身的实现与它怎样建共享资源，归系统组件，见下面的边界表。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 映射层自身的实现与它怎样建共享资源 | 系统：`d3d11on12.dll`、`d3d9on12.dll` 与 D3D12TranslationLayer |
| 共享堆与资源的建、私有数据格式与两个打开入口 | [共享堆与资源](../shared-resources/README.md)（`D12-SHR-RES`） |
| D3D 用户态驱动按描述块打开资源 | [D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`） |
| 同时访问的系统处理 | D3D11 运行时与规范：D3D11 驱动把所有共享资源按同时访问处理 |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shared_rules.h` | 头部与描述块绑定位的换算（含缓冲四位与 `DECODER`、`VIDEO_ENCODER`）、可共享形状与打开判定 |
| mesa 的 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h` | 描述块的布局与绑定位常量 |
| mesa 的 `src/gallium/frontends/d3d10umd/Resource.cpp` | D3D 用户态驱动按描述块打开的一路（含缓冲的共享打开） |
| mesa 的 `tests/d3d12probe/d3d12probe_on12.h` | `-on12 -share` 的七个共享子测试（六张纹理与一条缓冲） |

## 本目录的文件

- [design.md](design.md)：兼容标志只在运行时一侧的理由、绑定位换算的逐项表、补写的六位（缓冲四位与 `DECODER`、`VIDEO_ENCODER`）的承位置、版本口径与四种打开情形、当前实现状态。
- [testing.md](testing.md)：共享探针与开发板脚本的运行方法、结果行、判据与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
