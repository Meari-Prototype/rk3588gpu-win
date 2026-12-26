---
id: D12-SHR-RES
title: 共享堆与资源
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_shared_desc.h
  - mesa:src/panfrost/lib/pan_wddm_shared_layout.c
  - mesa:src/panfrost/d3d12/d3d12_shared_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shared.c
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_displayable.c
  - mesa:src/gallium/frontends/d3d10umd/common/SharedDesc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9SharedDesc.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shared_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shared_rules_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_texture.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 共享堆与资源

D3D12 建的堆与提交资源带一段跨进程可读的资源级私有数据；另一进程的 D3D12 驱动或 D3D 用户态驱动据此还原同一个堆与资源。共享栅栏见[共享栅栏](../shared-fences/README.md)，D3D11On12 与 D3D9On12 的资源标志与布局见[D3D11On12 与 D3D9On12 适配](../on12-interop/README.md)。

## 本目录的文件

- [design.md](design.md)：两段私有数据与各自的读者、创建的判定与次序、布局协商、打开的判定次序与还原、所有权与销毁。
- [reference.md](reference.md)：两个打开入口、描述块字段表、拒绝原因原文与日志行。
- [platform.md](platform.md)：运行时与 dwm 的规则、内核读私有数据的规则、开发板实测值。
- [testing.md](testing.md)：单测、探针 `-share` 的判定与开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：打开共享资源时的故障、原因与处理。
- [board-checks.psd1](board-checks.psd1)：开发板判据的机器可读写法（切片 `share-ds`），由 `tools/ci/board-run.ps1` 读取；判据的文字在 [testing.md](testing.md) 的"开发板判据"一节。

## 职责

- 负责：运行时建的每个堆在资源级私有数据前 56 字节之后写一段描述块，使另一个进程能按堆描述、资源描述与实际布局重建同一个对象。
- 负责：提交纹理在创建方按两个前端共用的布局函数计算布局，决定头部是否有效、D3D 用户态驱动能不能按描述块打开。
- 负责：`pfnCalcPrivateOpenedHeapAndResourceSizes` 与 `pfnOpenHeapAndResource` 两个打开入口；打开的堆用借来的分配建出，打开的缓冲与纹理按描述块或头部还原。
- 不负责：D3D11 建的共享资源的创建与打开，归 [D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）。
- 不负责：共享栅栏，归[共享栅栏](../shared-fences/README.md)（`D12-SHR-FENCE`）。
- 不负责：跨适配器共享的完整实现与跨节点能力，本模块只回答现有适配器上的三项能力并拒绝跨适配器纹理。

## 代码位置

| 文件 | 内容 |
|---|---|
| 两个前端共用的 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h` | 头部与描述块的布局、打包、描述块的逐字段核对 |
| 两个前端共用的 `src/panfrost/lib/pan_wddm_shared_layout.c`、`.h` | 按架构、格式、维度、尺寸与修饰符算共享分配的布局 |
| mesa 的 `src/panfrost/d3d12/d3d12_shared_rules.h` | D3D12 一侧的纯函数：标志换算、格式档、D3D11 可共享形状、头部计划、打开还原、跨适配器纹理的拒绝原因 |
| mesa 的 `src/panfrost/d3d12/d3d12_shared.c`、`.h` | 创建方的计划与建成后核对、打开方的判定与建堆、建缓冲与建纹理 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | 两个打开入口的装表与入参日志、建堆与资源入口的调用次序 |
| mesa 的 `src/panfrost/d3d12/d3d12_heap.c`、`.h` | 由借来的分配建堆、打开时的销毁分支 |
| mesa 的 `src/panfrost/d3d12/d3d12_texture.c`、`.h` | 在打开的堆上按布局路线建纹理 |
| mesa 的 `src/panfrost/d3d12/d3d12_displayable.c` | 交换链缓冲在可显示计划的头部之后接描述块 |
| mesa 的 `src/gallium/frontends/d3d10umd/common/SharedDesc.h` | D3D 用户态驱动把描述块换算成打开模板并核对 |
| mesa 的 `src/gallium/frontends/d3d10umd/d3d9/D3D9SharedDesc.h` | D3D9 用户态驱动打开描述块的来源判定（含视频格式退回头部）、四条 D3D9 拒绝、格式换算与各级子资源的几何 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shared_test.c`、`d3d12_shared_rules_test.c` | 本模块的单测 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_texture.h` | 内部接口的"纹理"一节（子头，只经伞头 `panvk_d3d12.h` 包含） |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `image_explicit_usable`、`image_query`、`memory_free`、`memory_open` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
