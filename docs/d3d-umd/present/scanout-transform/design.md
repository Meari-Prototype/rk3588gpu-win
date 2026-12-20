# 扫描变换与前缓冲渲染的设计

本文件写两个扫描输出入口怎样回答、为什么这样回答，以及不实现的部分。外部规则与开发板实测见 [platform.md](platform.md)，日志见 [reference.md](reference.md)。

## 概述

WDDM 2.6 起运行时在整屏翻页或叠加翻页之前调 `pfnQueryScanoutCaps`，查询这份资源扫描时要不要先做变换、扫描时序可不可预测；回答要求或希望变换时，运行时再调 `pfnPrepareScanoutTransformation`，让驱动把内容变换到真正被扫描的分配里 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3dwddm2_6ddi_query_scanout_caps.md]`。

本驱动建的可显示资源只有两种布局：线性与 16x16 SPARSE YTR 的 AFBC。两种都能被 VOP2 直接扫描，不存在"必须先变换才能扫描"的资源；查询只回答扫描时序，准备入口只做恒等变换该做的事。

判定是纯函数 `ScanoutCapsFor`（`ScanoutCaps.h`），输入只有资源句柄在不在、子资源号、资源的 mip 数与层数、有没有 KMT 分配、DXGI 格式与 DRM 修饰符；`VidPnSourceId` 与 `PlaneIdx` 只写进日志。两个入口共用它，因此同一份资源在两个入口得到同一个分类。

## 判定次序

| 次序 | 条件 | 标志 | 原因串 |
|---|---|---|---|
| 1 | `pFlags` 为空 | 不写 | `pFlags is NULL` |
| 2 | 资源句柄为空 | 0 | `no resource` |
| 3 | 子资源号 ≥ mip 数 × 层数 | 0 | `subresource out of range` |
| 4 | 资源没有 KMT 分配 | 0 | `not a scanout resource (no KMT allocation)` |
| 5 | 格式在这种布局下不能扫描 | 0 | `not scannable in this layout; no scanout transformation (flip is rejected and composed)` |
| 6 | 修饰符属于 AFBC 族 | 4 | `afbc: superblock rows are fetched ahead of the scan line` |
| 7 | 其余（线性、可扫描） | 0 | `linear: predictable top-to-bottom scan` |

- 次序固定，第一个命中的决定回答，后面的条件不再看。`pFlags` 为空时没有落点，连资源都不看。
- 输入全部是 DDI 参数与资源上的原值：`Resource::Format`、`pipe_resource` 的 `last_level + 1` 与 `array_size`、`Resource::hAllocation`、`ResourceModifierOf` 查到的修饰符。层数为 0（DDI 的 `ArraySize` 未指定）按单层算。
- 第 3 条的范围按 64 位算。mip 数与层数来自 8 位与 16 位字段，乘起来不会溢出。
- 第 4 条的理由：没有 KMT 分配的资源不会被内核翻页，运行时的查询同时发生（dwm 对候选资源逐个查询）。这类资源回答时序没有意义，标志 0 也不改变运行时的用法。
- 第 5 条的口径是 `FormatScanoutOkFor`（`UmdPolicy.h`，包装 `AfbcPrimary.h` 的 `ScannableWithAfbcFormat`）：六个 32 位 RGB 格式线性即可扫描，`R10G10B10A2_UNORM` 只有按 AFBC 建才可扫描，其余格式都不在这个表里。`DXGI_FORMAT_UNKNOWN`（0）也落在这一条。
- 第 6 条判族不判值：AFBC 修饰符的高 12 位是 ARM 厂商号与 AFBC 类别，带 SPLIT、TILED 的 AFBC 同样算；别的厂商号与 `DRM_FORMAT_MOD_INVALID` 按线性处理（`AfbcPrimary.h` 的 `ModifierIsAfbcFamily`）。
- 视频格式资源（NV12、YUY2、P010、AYUV）落在第 5 条：上表的格式表只管 RGB，视频格式的可扫描性由视频资源的分配分类与内核决定（`UmdPolicy.h` 的 `VideoAllocPlanFor`）。两者都回标志 0，不影响运行时的用法；日志的原因串对这类资源写"不能扫描"是不精确的，但回答本身保守正确（线性视频格式的确可预测时序）。

## 为什么只回答时序，不建影子分配

WDDM 2.6 的前缓冲渲染允许驱动把应用请求的不可显示格式另建一份可显示的"影子"分配，翻页时把内容变换进去 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/what-s-new-for-prior-wddm-2-x-versions.md:15-31]`。本驱动不这样做。

| 做法 | 代价 | 收益 |
|---|---|---|
| 不建影子分配（本驱动） | 线性 10 位、AFBC 落到 Esmart 窗口这类组合不能扫描，翻页被内核拒绝、退回 dwm 合成 | 每个可显示资源只有一份分配；两条扫描路线都已按布局建好 |
| 建影子分配 | 每个不可扫描的可显示资源多一份分配、每帧一次变换拷贝 | 线性 10 位缓冲能直接扫描 |

- DDI 只写"What the 'shadow' allocation …"，没有写影子分配的建法与交给翻页的方式，微软的两份驱动样例也没有实现这两个入口。按推断建影子分配，一旦交法不对，代价是每个可显示资源多一份分配而扫描路线仍然走不通。
- 现在的建资源路径已按内核报告的窗口类别选好布局，不存在"必须变换"的资源：`R10G10B10A2_UNORM` 按 AFBC 建才可扫描，这件事在建资源时就定了，见 [AFBC 主表面](../afbc-primary/README.md)。
- 不能扫描的组合退回合成是现行行为，功能不缺：画面照样上屏，只是多一次合成。

## 为什么 AFBC 报时序不可预测

VOP2 的扫描按行推进，但 AFBC 的数据不是按行读的：

- 布局是 16×16 的超级块，先读头部（偏移与尺寸表）、再读数据区；SPARSE 时块之间可以不相邻，YTR 打乱了块内行的次序 `[参考: docs/d3d-umd/present/afbc-primary/README.md]`。
- 解码器按自己的一排超级块节奏取数，某一行像素在扫描到它之前多久被读出，不随扫描行线性推进；前缓冲渲染写入一块正在被读的超级块时，屏上出现的不是整行新旧一致，而是块内一部分旧一部分新 `[推断: 依据是 afbc-primary 的布局公式与 docs/display/mpo/cluster-afbc/ 的解码器写法]`。
- 线性资源由 VOP2 逐行自上而下读，一行的读出时刻与扫描行对齐，前缓冲渲染只要在扫描行到达之前写完即可。

运行时用 `UNPREDICTABLE_TIMING` 调整前缓冲渲染的安全余量。两种错误的代价不对称：

| 回答 | 实际 | 结果 |
|---|---|---|
| 置 4（不可预测） | 不可预测（AFBC） | 余量放宽，正确 |
| 不置位（可预测） | 不可预测（AFBC） | 余量按逐行算，画到正在扫描的超级块上，出现撕裂 |
| 置 4 | 可预测（线性） | 余量偏保守，前缓冲渲染更早停手，画面不错 |

因此 AFBC 一律置 4，线性不置位。

## 准备入口为什么只提交渲染

`pfnPrepareScanoutTransformation` 的语义是把内容变换到影子分配 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3dwddm2_6ddi_prepare_scanout_transformation.md]`。本驱动不报变换，运行时不应调它；被调到时（例如别的组件按 `DESIRED` 以外的理由要求）做恒等变换唯一要做的事是：把设备上未提交的命令提交出去，让紧接着的翻页读到最新的资源内容。

- 提交只调 `pipe->flush(pipe, NULL, 0)`，与 `_Present` 先冲一次批用的是同一个调用；不等 GPU，翻页由内核与运行时排序。
- 不动资源、不动呈现状态、不建分配。
- 设备已判丢失时不再提交（与 `_ResolveSharedResource` 的做法相同），丢失已由 `SetErrorCb` 报过。
- 每次写一行原因，带资源、子资源、源号、平面、子矩形（为空时写 `whole`）与这份资源的分类。同一分类第一次写全行，之后计数、每 1024 次一行汇总。

## 不用内核的扫描能力查询

2.6 的核心层回调表有 `pfnQueryScanoutCapsCb`，内核另有适配器查询类型 `DXGKQAITYPE_SCANOUT_CAPS`（33）。两者都不用：

- 内核的 `DXGK_QUERY_SCANOUT_CAPS_OUT` 只有一个 `UINT Caps`，每一位的含义没有文档 `[SDK: shared/d3dkmddi.h:3018-3022]`；用户态这一侧的回答只依赖资源布局，不需要按源查询。
- 回调按 `VidPnSourceId` 查询，而本驱动的回答与源、平面无关；用了只会多一次往返与一套无文档的位约定。
- 回调结构里的这一项留在表里不取用，见 [D3D11.1 接口 › 设计](../../../d3d11/optional/ddi-2-x/design.md)。

## 并发与日志

- 两个入口各有一组 `static` 计数器，按回答分类各一个，不加锁：计数只用于限频，竞争最多多写或少写一行。
- 入口日志（`QueryScanoutCaps` 等）走详细开关，关键行按分类限频，见 [reference.md](reference.md)。

## 没实现

- 扫描时的旋转、缩放一类的变换，以及影子分配：理由见上面两节。可显示资源建成 AFBC 或线性、10 位资源的选段归 [AFBC 主表面](../afbc-primary/README.md)。
- 按 `VidPnSourceId` / 平面区分的回答：同一个资源在任何源与平面上的布局相同，按源区分没有可写的内容。
