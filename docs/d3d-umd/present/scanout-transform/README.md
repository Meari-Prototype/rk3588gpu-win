---
id: D3D-PRES-SCANX
title: 扫描变换与前缓冲渲染
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ScanoutCaps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/ResourceModifier.h
  - mesa:src/gallium/frontends/d3d10umd/common/AfbcPrimary.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ScanoutCaps_test.cpp
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 扫描变换与前缓冲渲染

本模块回答 D3D 运行时在翻页之前对扫描输出能力的询问：按资源布局说明扫描时序是否可预测，以及在运行时要求准备变换时把设备上未提交的渲染提交出去。

## 职责

- 负责：`pfnQueryScanoutCaps` 按资源布局回答扫描时序。AFBC 资源置 `UNPREDICTABLE_TIMING`，线性资源不置位；从不置 `TRANSFORMATION_REQUIRED` 与 `TRANSFORMATION_DESIRED`。
- 负责：`pfnPrepareScanoutTransformation` 被调到时提交设备上未提交的命令（不等 GPU）并写一行原因；资源与呈现状态都不动。
- 负责：判定写成纯函数 `ScanoutCapsFor`（`ScanoutCaps.h`），在电脑上单测。
- 不负责：不建影子分配，不做扫描时的旋转、缩放一类的变换。
- 不负责：可显示资源建成 AFBC 或线性，见 [AFBC 主表面](../afbc-primary/README.md)。
- 不负责：翻页与叠加呈现的交帧，见 [flip 与合成交换链](../flip-swapchain/README.md)与[用户态叠加呈现](../mpo-present/README.md)。
- 不负责：内核的扫描能力查询（`DXGKQAITYPE_SCANOUT_CAPS`），见[内核侧呈现](../../../display/present/README.md)。

## 回答什么

判定只看资源的布局，不看 `VidPnSourceId` 与 `PlaneIdx`（同一个资源在任何源与平面上布局相同）；后两项只写进日志。下表按判定次序排列，第一个命中的决定回答。

| 情形 | 标志 | 原因串 |
|---|---|---|
| `pFlags` 为空 | 不写 | `pFlags is NULL` |
| 资源句柄为空 | 0 | `no resource` |
| 子资源号越出 mip 数 × 层数 | 0 | `subresource out of range` |
| 资源没有 KMT 分配（不会被翻页） | 0 | `not a scanout resource (no KMT allocation)` |
| 格式在这种布局下不能扫描（例如线性 10 位） | 0 | `not scannable in this layout; no scanout transformation (flip is rejected and composed)` |
| 修饰符属于 AFBC 族 | 4 | `afbc: superblock rows are fetched ahead of the scan line` |
| 其余（线性、可扫描） | 0 | `linear: predictable top-to-bottom scan` |

- 标志位的取值：`NONE` 0、`TRANSFORMATION_REQUIRED` 1、`TRANSFORMATION_DESIRED` 2、`UNPREDICTABLE_TIMING` 4 `[SDK: um/d3d10umddi.h:6521-6527]`。
- 标志 0 即"不要求变换、不希望变换，扫描时序可预测"。运行时据此安排前缓冲渲染的安全余量；报可预测而实际不可预测时会出现撕裂，AFBC 一律置 4。
- 不能扫描的组合由翻页的询问与内核核对拒绝、退回 dwm 合成，本入口不改判：查询仍按标志 0 回答，原因写"不能扫描"那一条。
- 视频格式资源（NV12、YUY2 等）在本判定里落到"不能扫描"那一条：格式表只管六个 32 位 RGB 与 `R10G10B10A2_UNORM`，视频格式的可扫描性由视频资源的分配分类与内核决定，见[视频格式资源](../../../video/d3d11-video/formats/design.md)。两者都回标志 0，不影响运行时的用法。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 可显示资源建成 AFBC 或线性、10 位资源的选段 | [AFBC 主表面](../afbc-primary/README.md) |
| 翻页与叠加呈现的交帧、交不出去时的回退 | [flip 与合成交换链](../flip-swapchain/README.md) |
| 叠加平面的能力核对与内核参数 | [用户态叠加呈现](../mpo-present/README.md) |
| 内核的扫描能力查询与扫描寄存器的写入 | [内核侧呈现](../../../display/present/README.md) |
| 渲染命令的提交与栅栏 | [提交与栅栏](../../gallium/flush-wait/README.md) |
| 设备丢失的判定与上报 | [设备丢失](../../gallium/device-lost/README.md) |

## 依赖与被依赖

- 依赖：资源的 DXGI 格式与 `pipe_resource` 的 mip 数、层数；panfrost 的格式修饰符查询（`ResourceModifier.h`）；设备的 `pipe_context`（准备入口提交渲染）。
- 被依赖：运行时的翻页流程按本模块的回答决定是否调用准备入口。

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：[呈现与全屏](../../../d3d9/present/README.md)（`D9-PRES`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）、[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
<!-- docs-tree:deps:end -->

## 代码位置

| 内容 | 位置 |
|---|---|
| 判定次序与原因串 | `src/gallium/frontends/d3d10umd/d3d11/ScanoutCaps.h` 的 `ScanoutCapsFor`、`ReasonName` |
| 两个入口的实现与日志 | 同目录 `DeviceFuncsWddm.cpp` 的 `QueryScanoutCapsWddm2_6`、`PrepareScanoutTransformationWddm2_6` |
| 资源的格式、mip 数与层数、KMT 分配 | 同目录 `State.h` 的 `Resource`（`Format`、`resource`、`hAllocation`）、`Resource.cpp` 的 `CreateSharedResource` |
| 格式修饰符 | `ResourceModifier.h` 的 `ResourceModifierOf`；AFBC 族判据在 `AfbcPrimary.h` 的 `ModifierIsAfbcFamily` |
| 可扫描格式 | `AfbcPrimary.h` 的 `ScannableWithAfbcFormat`（`UmdPolicy.h` 的 `FormatScanoutOkFor` 是它的包装） |
| 单测 | 同目录 `ScanoutCaps_test.cpp`；登记在 `src/panfrost/lib/kmod/meson.build` 的 `d3d10umd_scanout_caps` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| dwm 日志出现 `QueryScanoutCaps #1024: same answer as the first line …` | 每种回答第一次写全行，之后每 1024 次一行汇总；dwm 的查询频率随场景变：桌面空闲时约 50 分钟 60～120 次，`-dflip`、`-mpo` 探针运行期间约每秒 16～19 次。因此桌面空闲时 7～14 小时才出一行，探针运行期间约每分钟一行 | 看行里的 `reason` 与 `flags` | 正常现象 |
| AFBC 资源回答 `flags=0` | 修饰符查询失败，按线性处理 | 看同一行的 `modifier=`；查 panfrost 的 `resource_get_param` 有没有回 `PIPE_RESOURCE_PARAM_MODIFIER` | 修饰符为 0 时查资源是不是按 AFBC 建的，见 [AFBC 主表面 › 排障](../afbc-primary/README.md#排障) |
| 10 位线性资源回答 `not scannable in this layout` | 线性 10 位不能扫描 | 看行里的 `format=`、`modifier=` | 预期行为：翻页被拒、退回合成；要让 10 位扫描，资源要建成 AFBC |
| 日志出现 `PrepareScanoutTransformation: no transformation is reported …` | 运行时按自己的理由要求准备变换，而本驱动没有报过 `REQUIRED` / `DESIRED` | 看行里的 `classification` | 驱动只提交渲染并记一行，不改状态；连续出现时查是不是别的组件要求了变换 |
| 画面前缓冲渲染出现撕裂 | AFBC 资源没有被判成 AFBC 族，回答成了可预测时序 | 看该资源的 `QueryScanoutCaps` 行 `modifier=` 与 `flags=` | 修饰符为 AFBC 而 `flags=0` 时查 `ModifierIsAfbcFamily` 的族判据 |

## 本目录的文件

- [design.md](design.md)：判定次序、两个入口的流程、设计选择与不实现的部分。
- [reference.md](reference.md)：日志行、计数器与限频。
- [platform.md](platform.md)：D3D 运行时与 dwm 一侧的规则、开发板实测。
- [testing.md](testing.md)：单测覆盖什么、怎么运行、验证记录。
