---
id: D3D-RES-UPLD
title: 资源与上传
paths:
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdResPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdFormatNames.h
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/auxiliary/util/u_surface.c
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
---
# 资源与上传

把 D3D10 的缓冲与纹理建成 gallium 资源，并处理 CPU 侧的映射、上传、拷贝与解析。

## 职责

- 负责：`CreateResource` 把建资源参数翻成 `pipe_resource` 模板，再向屏要资源，写入初始数据。
- 负责：共享、`BIND_PRESENT` 与主表面资源采用前端自建分配，其余经设备分配。
- 负责：`ResourceMap` 把 D3D 的映射方式翻成 `PIPE_MAP_*`，含不阻塞映射。
- 负责：`UpdateSubresource` 从系统内存写入子资源。
- 负责：满足条件的 `CopyResource` 与 `CopySubresourceRegion` 经 GPU blit，其余经 CPU 拷贝；`ResolveSubresource` 经 GPU blit。
- 负责：CPU 映射不了的资源在建资源时带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，交驱动处理。
- 负责：`DestroyResource` 的去映射、摘视图与释放顺序。
- 负责：映射失败与建资源失败向运行时报什么。
- 不负责：共享句柄的两种形态、打开方校验与跨进程同步，归[跨进程共享资源](../shared-resources/README.md)（`D3D-RES-SHR`）。
- 不负责：格式的翻译表与能力问答，归[格式能力](../formats/README.md)（`D3D-RES-FMT`）。
- 不负责：显存分配、导入、让出与收回，归[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）与[显存让出与收回](../offer-reclaim/README.md)（`D3D-RES-OFFER`）。
- 不负责：多重采样的支持范围与解析后的读回，归[多重采样](../../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`）。
- 不负责：设备丢失后怎样向运行时报移除，归[设备丢失](../../gallium/device-lost/README.md)（`D3D-GAL-LOST`）。
- 不负责：交换链的呈现路线，归[flip 与合成交换链](../../present/flip-swapchain/README.md)（`D3D-PRES-FLIP`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 建资源 | `D3D-RES-UPLD-CREAT` | 把 DDI 参数翻成模板，选分配路线，写入初始数据 | `Resource.cpp` 的 `translate_resource_usage`、`translate_resource_flags`、`CalcPrivateResourceSize`、`subResourceBox`、`CreateResource`、`CreateResource11`、`CreateResource11WithTextureLayout`、`CreateResource11Wddm2_0`、`SetAllocationOwner` |
| 映射与去映射 | `D3D-RES-UPLD-MAP` | 翻映射方式、判忙、上报失败、返回行距 | `Resource.cpp` 的 `ResourceMap`、`ResourceUnmap`、`MapStillDrawing`、`MapFailed`、`ResourceIsStagingBusy` |
| 拷贝与解析入口 | `D3D-RES-UPLD-COPY` | 整资源、区域拷贝与解析的三个 DDI 入口 | `Resource.cpp` 的 `ResourceCopy`、`ResourceCopyRegion`、`ResourceResolveSubResource`、`ResourceReadAfterWriteHazard` |
| 上传与销毁 | `D3D-RES-UPLD-UPTD` | 从系统内存写入子资源；按顺序拆掉一个资源 | `Resource.cpp` 的 `ResourceUpdateSubResourceUP`、`DestroyResource` |
| panfrost 的布局选择 | `D3D-RES-UPLD-TILE` | 按格式与绑定选线性、AFBC 或 16x16 平铺 | `pan_resource.c` 的 `panfrost_is_2d`、`panfrost_should_afbc`、`panfrost_should_tile_afbc`、`panfrost_should_pack_afbc`、`panfrost_should_tile`、`panfrost_should_afrc`、`panfrost_best_modifier` |
| panfrost 的映射与同步 | `D3D-RES-UPLD-PMAP` | 判忙、按方向等批、`DISCARD` 换 BO、平铺与 AFBC 的暂存复制 | `pan_resource.c` 的 `panfrost_ptr_map`、`panfrost_ptr_unmap`、`panfrost_resource_create`、`panfrost_resource_from_handle` |

## CPU 映射不了的资源

合成交换链与翻页模型的缓冲按 `F_DISPLAYABLE | F_NO_CPU_VISIBLE`（0x21）建，内核不报 CpuVisible，`D3DKMTLock2` 返回 `0xC000000D`。这类资源（`UmdPolicy.h` 的 `AllocPrivCpuInvisible`）建 pipe 资源时带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，拷贝与映射由驱动经暂存资源或 GPU 拷贝完成；前端的 CopyResource、CopySubresourceRegion 与 DXGI Blt 都只调驱动的入口，不另选路。

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `D3D11CreateDevice` 返回 `0x887a0020`，dwm 反复崩 | 10.1 设备的格式问答族内不一致 | 见[设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`）的排障 | 修格式问答，见[格式能力](../formats/README.md)（`D3D-RES-FMT`） |
| 建资源返回 `E_OUTOFMEMORY`，日志有 `unmapped format … rejected` 或 `unsupported format` | 该 DXGI 格式翻不成 pipe 格式，或屏不支持该格式与绑定 | 日志里的格式名，与 `CheckFormatSupport` 的答案 | 应用要换格式 |
| 应用 `Map` 返回 `DXGI_DDI_ERR_WASSTILLDRAWING` 后一直不成功 | 资源一直被 GPU 写 | 日志 `ResourceMap #n: DONOTWAIT and the resource is still in use` | 应用要轮询到成功，或去掉 `DO_NOT_WAIT` |
| `Map` 返回 `E_FAIL`，日志有 `map failed; device not lost` | 映射失败但设备没丢 | 同一行日志 | `ResourceMap` 返回 `E_FAIL` 时没有取得指针，调用方无法写入，资源内容不更新；报错条件见 [design.md 的 D3D-RES-UPLD-MAP](design.md#D3D-RES-UPLD-MAP%20映射与去映射) |
| 映射或上传后内容不对，资源是共享面 | CPU 访问绕过了运行时的 GPU 等待 | 日志里的共享同步行 | 见[跨进程共享资源 › 跨进程同步](../shared-resources/design.md#D3D-RES-SHR-SYNC%20跨进程同步) |
| 拷贝后内容不对 | CopyResource 与 CopySubresourceRegion 由驱动的 `resource_copy_region` 选路 | 日志 `CopyEntry` 行的两边资源与区域，见 [reference.md](reference.md) | 查驱动一侧的拷贝路线（`pan_resource.c` 的 `resource_copy_region`）；前端没有选路开关 |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 共享句柄的两种形态、打开方校验、跨进程同步 | [跨进程共享资源](../shared-resources/README.md)（`D3D-RES-SHR`） |
| 格式的翻译表与能力问答 | [格式能力](../formats/README.md)（`D3D-RES-FMT`） |
| 显存分配、导入、让出与收回 | [设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）、[显存让出与收回](../offer-reclaim/README.md)（`D3D-RES-OFFER`） |
| 多重采样的支持范围与解析后的读回 | [多重采样](../../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`） |
| 设备丢失后怎样向运行时报移除 | [设备丢失](../../gallium/device-lost/README.md)（`D3D-GAL-LOST`） |
| 交换链的呈现路线 | [flip 与合成交换链](../../present/flip-swapchain/README.md)（`D3D-PRES-FLIP`） |
| 按谓词跳过绘制 | [查询](../../pipeline/queries/README.md)（`D3D-PIPE-QRY`） |

## 代码位置

| 层 | 文件与函数 |
|---|---|
| DDI 入口 | `src/gallium/frontends/d3d10umd/Resource.cpp`：`CalcPrivateResourceSize`、`CreateResource`、`CreateResource11`、`CreateResource11Wddm2_0`、`OpenResource`、`DestroyResource`、`ResourceMap`、`ResourceUnmap`、`ResourceCopy`、`ResourceCopyRegion`、`ResourceResolveSubResource`、`ResourceIsStagingBusy`、`ResourceUpdateSubResourceUP`、`ResourceReadAfterWriteHazard` |
| 参数翻译 | 同文件的 `translate_resource_usage`、`translate_resource_flags`、`subResourceBox` |
| 映射失败的上报 | `Resource.cpp` 的 `MapFailed` 与 `MapStillDrawing`；判定在 `UmdPolicy.h` |
| 资源对象 | 同目录 `State.h` 的 `Resource` |
| 布局选择 | `src/gallium/drivers/panfrost/pan_resource.c` 的 `panfrost_best_modifier`、`panfrost_should_afbc`、`panfrost_should_tile` |
| 建资源与 BO | 同文件的 `panfrost_resource_create`、`panfrost_resource_from_handle` |
| 映射 | 同文件的 `panfrost_ptr_map`（含判忙）、`panfrost_ptr_unmap` |
| 拷贝 | 同文件的 `resource_copy_region`（接 `util_resource_copy_region`）、`src/gallium/auxiliary/util/u_surface.c` |
| 设备函数表 | `src/gallium/frontends/d3d10umd/Device.cpp` |

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D3D-LOAD`）
被依赖：[OpenCL 功能与互操作](../../../compute/opencl-features/README.md)（`CMP-FEAT`）、[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[呈现与 DXGI](../../present/README.md)（`D3D-PRES`）、[可读写资源](../../../d3d11/uav/README.md)（`D11-UAV`）、[资源共享与互操作](../../../d3d12/sharing/README.md)（`D12-SHR`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：七个微模块的流程、数据归属、边界情况与设计选择。
- [reference.md](reference.md)：入口一览、映射的入参、日志行、开关。
- [platform.md](platform.md)：D3D 运行时对映射与上传的规则，Mali 与 panfrost 的布局与映射行为。
- [testing.md](testing.md)：单测、探针与开发板验证记录。
