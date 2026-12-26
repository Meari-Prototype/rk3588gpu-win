# 扫描变换与前缓冲渲染的外部规则

这里写 D3D 运行时与 Mali-G610 一侧的规则，以及开发板实测。本项目的做法见 [README.md](README.md) 与 [design.md](design.md)。

## D3D 运行时与 DXGI

| 规则 | 内容 | 依据 |
|---|---|---|
| 何时查询 | WDDM 2.6 起，运行时在整屏翻页或叠加翻页之前调 `pfnQueryScanoutCaps`；回答里要求变换，或希望变换而应用没有关掉时，再调 `pfnPrepareScanoutTransformation` | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3dwddm2_6ddi_query_scanout_caps.md]` |
| 窗口 flip 模型不调 | Windows 10 1903 起，窗口 flip 模型的呈现不调这两个入口，因为运行时不知道这一帧会不会升级成独立翻转、用哪个源与平面 | 同上 |
| 两位不得同时置 | `TRANSFORMATION_REQUIRED` 与 `TRANSFORMATION_DESIRED` 不得同时置 | 同上 |
| 时序总要回答 | 无论要不要变换，驱动都要说明扫描时序可不可预测；运行时用它调整前缓冲渲染的安全余量 | 同上 |
| 标志取值 | `NONE` 0、`TRANSFORMATION_REQUIRED` 1、`TRANSFORMATION_DESIRED` 2、`UNPREDICTABLE_TIMING` 4 | `[SDK: um/d3d10umddi.h:6521-6527]` |
| 准备入口的语义 | 驱动把内容从输入资源变换到"shadow"分配，运行时可以只要求更新一小块区域 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3dwddm2_6ddi_prepare_scanout_transformation.md]` |
| 前缓冲渲染的目的 | 让应用把内容直接画进可显示表面，省掉每个窗口一份合成缓冲 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/what-s-new-for-prior-wddm-2-x-versions.md:15-31]` |
| 扫描的推进 | 扫描从 VBlank 之后不久开始、自上而下，在下一个 VBlank 前不久完成；像素时钟与数据布局（尤其压缩）会使不完全如此 | 同上 |
| 内核的回调 | 核心层回调表有 `pfnQueryScanoutCapsCb`，按 `VidPnSourceId` 回一个 `UINT` 能力值 | `[SDK: um/d3d10umddi.h:7039-7042]` |
| 内核的查询 | `DXGKQAITYPE_SCANOUT_CAPS` = 33，输出结构只有一个 `UINT Caps`，每一位的含义没有文档 | `[SDK: shared/d3dkmddi.h:1849、:3018-3022]` |

## dwm 与开发板实测

开发板（Mali-G610）上依次运行独占全屏、直接翻转、叠加三个探针，同时取 dwm 的用户态日志与内核日志增量：

| 事实 | 内容 |
|---|---|
| 探针进程不调这两个入口 | 三个探针进程（独占全屏、直接翻转、叠加）的 `QueryScanoutCaps` 与 `PrepareScanoutTransformation` 都是 0 次：窗口 flip 模型的呈现到驱动是 Blt 类，与文档一致 |
| dwm 只查询、不准备 | dwm 每帧只调 `QueryScanoutCaps`，`PrepareScanoutTransformation` 0 次 |
| 参数固定 | 每一行的 `device` 与 `resource` 相同，`subresource=0`、`VidPnSourceId=0`、`plane=0`；叠加运行期间也没有对平面 1 的查询 |
| 被查询的资源 | dwm 主表面翻转链的可显示缓冲：`B8G8R8A8_UNORM`（格式 87）、AFBC 修饰符 `0x0800000000000051`、1920×1080、`MiscFlags` 0x20000，建为 AFBC 主表面 |
| 查询频率 | `-dflip`（约 15.6 s）与 `-mpo`（约 19.3 s）期间各约 300 次，约每秒 16～19 次；独占全屏期间几乎不调 |
| 内核没有查询 | 内核日志增量里没有 `SCANOUT_CAPS` 或适配器查询 33 的行 |

- 结论：窗口 flip 模型与叠加的呈现不由应用进程调这两个入口；dwm 在翻转或叠加的画面存在时按帧对自己的主表面查询。用户态的回答只需按资源布局给。
- 这些取值同时是单测的真实输入，见 [testing.md](testing.md)。

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 线性扫描 | VOP2 逐行自上而下读线性缓冲，一行的读出时刻与扫描行对齐 | [AFBC 主表面](../afbc-primary/README.md) |
| AFBC 布局 | 16×16 的超级块，头部（偏移与尺寸表）与数据区分开；本驱动主表面用 16×16、SPARSE、YTR 一种修饰符 | 同上 |
| AFBC 解码 | 解码器按超级块取数，一行像素不按扫描行线性读出 | [Cluster 与 AFBC](../../../display/mpo/cluster-afbc/design.md)、[推断] |
| 可扫描的格式 | 六个 32 位 RGB 格式线性即可扫描；`R10G10B10A2_UNORM` 只有按 AFBC 建才可扫描 | `src/panfrost/win32_umd_common/pan_wddm_display.h` 的 `pan_wddm_display_format_scannable` |
| 窗口类别 | 能不能扫描还取决于资源落在哪个窗口：Esmart 窗口不接受 AFBC。这一判定在翻页的询问与内核核对里做，不在本模块 | [AFBC 主表面](../afbc-primary/README.md) |
| 分配的布局在建资源时定 | 前端按内核报告的窗口类别选择线性或 AFBC，建好之后不再改 | 同上 |
