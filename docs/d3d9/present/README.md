---
id: D9-PRES
title: 呈现与全屏
paths: []
---
# 呈现与全屏

上级：[D3D9 用户态驱动](../README.md)。

本中模块管 D3D9 帧的出口：`pfnPresent` 把帧以 KMT 分配句柄的形式经运行时回调 `pfnPresentCb` 交给 dxgkrnl，交帧前在交帧用的上下文上登记 GPU 拷贝程序；全屏独占与换模式、设备丢失与移除归另两个下级模块。

## 下级模块怎样配合

1. [窗口呈现](windowed/README.md)（`D9-PRES-WIN`）：`pfnPresent` 与 `pfnPresent1` 的交帧出口判定、`D3DDDICB_PRESENT` 的字段口径、GPU 拷贝程序的建与登记、`pfnFlush1` 的冲批。`pfnPresent` 已实现并上板（三架构建成设备、窗口与 WPF 帧上屏，见[d3d9probe](../testing/d3d9probe/README.md)的验证记录）；`pfnPresent1` 与 `pfnFlush1` 经过同一条交帧与冲批路径。开发板实测：TrackMania 从窗口 `Reset` 到全屏的那一帧经 `pfnPresent1` 交出（`flags=0x00000001`，`D3D9PresentCb` 返回 `hr=0`）。在 Unigine 的逐调用跟踪中，驱动收到 `pfnFlush1`。`d3d9probe` 没有调用 `PresentEx` 的用例。开发板上没有覆盖多源与脏矩形的用例。
2. [全屏独占与换模式](fullscreen/README.md)（`D9-PRES-FULL`）：主表面（`Flags.Primary`）的自建分配与扫描格式、仅携带 Flip 一类标志的帧经同一条交帧回调路由内核翻页、翻页间隔与立即翻页标志的照传、换模式时新主表面的核对与当前扫描主表面的记录。驱动自己不改分辨率与刷新率，模式由内核的 VidPn 提交决定；Gamma 与光标由运行时与内核处理，驱动侧没有入口。开发板实测：探针 `-fs` 的独占全屏主表面与换模式通过（`fs_mode720`、`fs_modeback`：经 `ResetEx` 换到 1280×720 再换回）。探针 `-fsreset` 的窗口 `Reset` 到全屏通过。仅携带 Flip 的翻页帧、翻页间隔与模式应答三项没有直接的开发板证据。
3. [设备丢失与移除](device-lost/README.md)（`D9-PRES-LOST`）：设备状态机（ok / lost / removed）；回调返回 `D3DDDIERR_DEVICEREMOVED`、全屏翻页交帧失败、整卡复位三种进入方式；之后的入口按 `D3DDDIERR_DEVICEREMOVED` 拒绝提交；运行时 `Reset` 重建主表面时清可恢复的丢失。开发板实测：探针 `-fs` 的 `fs_reset`、`fs_rebuild` 通过。探针 `-removed` 在完整回归中 `pass=6`。整卡复位时运行时先于驱动识别出移除。回调返回错误码这一进入方式由驱动先察觉，开发板上没有触发它的场景。
4. [直接翻转、叠加与呈现时长](mpo/README.md)：`CheckDirectFlipSupport`、`CheckMultiPlaneOverlaySupport`、`PresentMultiPlaneOverlay` 与 `CheckPresentDurationSupport` 四个入口，以及 `pfnGetCaps` 的叠加能力类型 47 与 49。判定与 D3D11 一侧共用（`MpoPresent.h`、`pan_wddm_display.h`），内核查询在 `MpoKernel.cpp`。dwm 在本 GPU 上走 D3D11 一侧；D3D9 一侧的三个查询入口由功能等级 9_x 的 D3D11 设备经 10Level9 层触达 [推断]，叠加呈现入口只由合成器调。探针 `d3d9probe -mpo` 对照 9_3 与 11_x 两侧的答案；D3D9 的入口在开发板上尚未收到调用。

共用的数据与规则：

- 交帧的源：呈现用表面的 KMT 分配句柄（`D3D9SubResource` 的 `allocation` 字段）由[资源与分配](../resources/alloc/README.md)（`D9-RES-ALLOC`）建出；只有自建分配的表面交得出去，屏建资源与多采样面返回 `no-source-allocation` / `msaa-source-unresolved`。
- 交帧的上下文：设备 pipe 的 panfrost 组映射出的运行时上下文句柄；组重建后句柄变化，登记随之失效。登记与停用状态记在设备对象（`D3D9Private.h` 的 `D3D9Device`，`present_kit*` 字段）。
- 日志：交帧成败各一条限频行（`D3D9PresentCb ok|FAILED`）；拒绝与跳过按原因写对象、字段、取值，同一原因只写第一次、之后只计数。

边界：

| 不管什么 | 归谁 |
|---|---|
| 呈现用表面的自建分配、分配私有数据与形态日志 | [资源与分配](../resources/alloc/README.md)（`D9-RES-ALLOC`） |
| GPU 拷贝程序本体、内核侧登记与模板流 | [blit 交换链](../../d3d-umd/present/blt-swapchain/README.md)（`D3D-PRES-BLT`）；内核侧见[内核侧呈现](../../display/present/README.md)（`DSP-PRES`） |
| 设备函数表的填表与未实现桩 | [设备与状态](../device/README.md)（`D9-DEV`） |
| dxgkrnl 的暂存表面、合成与 TDR 行为 | [dxgkrnl](../../external/dxgkrnl/README.md)（`EXT-DXG`） |
| 探针与回归对交帧的验证 | [D3D9 测试与验证](../testing/README.md)（`D9-TEST`） |

## 依赖与被依赖

- 依赖：[资源与传输](../resources/README.md)（`D9-RES`）——交帧的源与目的是资源模块建出的资源与分配；[呈现与 DXGI](../../d3d-umd/present/README.md)（`D3D-PRES`）——GPU 拷贝程序与登记机制同源，D3D10/11 前端是同一套做法。
- 被依赖：[D3D9 测试与验证](../testing/README.md)（`D9-TEST`）——探针的交帧判据与排障引用本模块的日志与判定。

## 本目录的文件

只有本文件；下级模块见下面的目录。

## 下级模块

<!-- docs-tree:begin -->
- [窗口呈现](windowed/README.md)（`D9-PRES-WIN`）：Present 转到运行时回调；D3D9Ex 翻页模型；Present1 与 Flush1。
- [全屏独占与换模式](fullscreen/README.md)（`D9-PRES-FULL`）：全屏独占的翻页、换分辨率与主表面的扫描格式核对。
- [设备丢失与移除](device-lost/README.md)（`D9-PRES-LOST`）：Alt+Tab 丢失与恢复；整卡复位后设备移除。
- [直接翻转、叠加与呈现时长](mpo/README.md)（`D9-PRES-MPO`）：D3D9 的 CheckDirectFlipSupport、CheckMultiPlaneOverlaySupport、PresentMultiPlaneOverlay、CheckPresentDurationSupport；能力类型 47 与 49。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| 交帧 | Present 时把源面的 KMT 分配句柄经 `pfnPresentCb` 交给运行时与 dxgkrnl |
| 自建分配 | 前端自己调 `pfnAllocateCb` 建的内核分配，挂运行时资源句柄 |
| GPU 拷贝程序 | 交帧前登记到上下文的拷贝模板流，GPU 在应用队列上把源拷到目的 |
| 暂存表面 | dxgkrnl 在应用设备里建的标准类型 3 分配；GPU 拷到它，系统再按 CPU 读出合成 |

其余术语见[上级文档](../README.md#术语)。
