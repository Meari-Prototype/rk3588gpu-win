---
id: D9-RES
title: 资源与传输
paths: []
---
# 资源与传输

上级：[D3D9 用户态驱动](../README.md)。

本中模块管 D3D9 资源对象的一生：创建与打开时分配内核分配并按两级分配私有数据记账；存续期间按锁标志映射 CPU 访问，把改动的子资源上传到 GPU；拷贝、填充与 mip 生成在资源之间传输像素。

## 下级模块怎样配合

1. [资源与分配](alloc/README.md)（`D9-RES-ALLOC`）：`pfnCreateResource` 建资源对象，按资源类型分流——呈现用表面由前端自建内核分配，其余要 GPU 的资源经 gallium 由 panfrost 建，纯 CPU 资源不建分配；`pfnOpenResource` 按同一套私有数据还原；销毁时按归属收回分配。
2. [Lock 与上传](lock/README.md)（`D9-RES-LOCK`）：`pfnLock`/`pfnUnlock` 把锁标志映射成 gallium 映射位；不需读回的资源映射 CPU 后备，需读回的资源先 GPU 拷贝再映射；写锁的内容在绘制或拷贝前上传。
3. [位块传输与填充](blt/README.md)（`D9-RES-BLT`）：`pfnBlt`、`pfnColorFill`、`pfnDepthFill`、`pfnCaptureToSysMem` 与 `pfnGenerateMipSubLevels` 在资源之间拷贝与填充，按目的与源的形态分流到 GPU 拷贝、CPU 读回或后备间拷贝。
4. [共享资源与显存让出](shared-offer/README.md)（`D9-RES-SHR`）：共享句柄、显存让出与收回、`CreateResource2` 已接；完整说明见该模块。
5. [查询](queries/README.md)（`D9-RES-QRY`）：事件与遮挡查询已翻成 gallium 查询；入口与等待语义见该模块。
6. [可选资源入口](optional/README.md)（`D9-RES-OPT`）：`UpdateSubresourceUP` 把系统内存写进子资源，`Discard` 收下丢弃提示，`SetConvolutionKernelMono` 记录卷积核，`ComposeRects` 核对参数后按一位格式不支持拒绝。

共用的数据与规则：

- 资源对象 `D3D9Resource` 与每面子资源 `D3D9SubResource`（`D3D9Private.h`）：gallium 资源 `pipe_resource`、分配句柄、CPU 后备缓冲与脏标记、读回资源、managed 上传的源与目的链接。分配模块建出这些字段，锁与拷贝模块读写。
- 两级分配私有数据：资源级 `RKG_SURF_PRIV` 与分配级 `RKG_ALLOC_PRIV2`（契约在 `driver/rk3588gpu_wddm.h`）。前端与内核驱动的分配契约由分配模块写入与解码，锁与拷贝模块经分配句柄访问同一块内存。
- CPU 后备与脏标记：写锁、初始数据与部分矩形填充先进 CPU 后备并置脏标记，绘制或拷贝前由 `D3D9Resource.cpp` 的 `D3D9UploadSubResource` 一次上传；上传后读回池的后备内存随即释放。
- 日志：拒绝与失败写对象、字段、取值与返回码，同一个原因只写第一次、之后只计数；建资源的形态表按每种形态记一行。

边界：

| 不管什么 | 归谁 |
|---|---|
| `pfnPresent` 与交帧前 GPU 拷贝程序的登记 | [窗口呈现](../present/windowed/README.md)（`D9-PRES-WIN`） |
| 渲染状态、绘制与固定功能着色器 | [设备与状态](../device/README.md)（`D9-DEV`） |
| 分配的内核机制：`Lock2`/`Unlock2`、BO 生命周期、销毁归属、让出前的解除映射 | [用户态公共层 › kmod Windows 后端](../../umd-common/kmod-win/README.md)（`UMC-KMOD`） |
| panfrost 屏的资源实现：布局选择、映射、丢弃换 BO | [D3D 用户态驱动 › Gallium 后端](../../d3d-umd/gallium/panfrost-win/README.md)（`D3D-GAL-PANF`） |
| 视频入口 | [D3D9 视频](../../video/dxva2/README.md)（`VID-D9V`） |
| 叠加、直接翻转与呈现时长 | [直接翻转、叠加与呈现时长](../present/mpo/README.md)（`D9-PRES-MPO`） |

## 依赖与被依赖

- 依赖：[设备与状态](../device/README.md)（`D9-DEV`）——资源入口是设备函数表的成员，设备对象、运行时回调与 gallium 上下文由建设备建出；panfrost 屏与 kmod 后端提供资源与映射实现。
- 被依赖：[呈现与全屏](../present/README.md)（`D9-PRES`）——呈现的源与目的是本模块建出的资源；[着色器翻译](../shaders/README.md)（`D9-SHD`）与绘制路径使用本模块上传后的资源。

## 本目录的文件

只有本文件；下级模块见下面的目录。

## 下级模块

<!-- docs-tree:begin -->
- [资源与分配](alloc/README.md)（`D9-RES-ALLOC`）：资源建毁、分配私有数据、格式与类型映射；立方体、体纹理与 mip。
- [Lock 与上传](lock/README.md)（`D9-RES-LOCK`）：Lock 与 Unlock；动态缓冲的丢弃与不覆盖。
- [位块传输与填充](blt/README.md)（`D9-RES-BLT`）：Blt、StretchRect、ColorFill、生成 mip 与 GetRenderTargetData。
- [共享资源与显存让出](shared-offer/README.md)（`D9-RES-SHR`）：D3D9Ex 共享句柄（WPF 与 D3D11 互操作）；显存让出与 CreateResource2。
- [查询](queries/README.md)（`D9-RES-QRY`）：事件、遮挡与时间戳查询。
- [可选资源入口](optional/README.md)（`D9-RES-OPT`）：D3D9Ex 的 ComposeRects、SetConvolutionKernelMono，WDDM 1.3 的 Discard 与 UpdateSubresourceUP。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| 自建分配 | 前端自己调 `pfnAllocateCb` 建的内核分配，挂运行时资源句柄 |
| 屏建资源 | 经 gallium `resource_create` 由 panfrost 建的资源与分配 |
| CPU 后备 | 子资源在 CPU 侧的系统内存副本；写锁先写入这里，绘制前上传 |
| 读回资源 | 按 STAGING 用途临时建的 gallium 资源；先拷入再映射，用于渲染目标的 CPU 读回 |
| 子资源 | 一张面：2D 的一级 mip、立方体的一张面、体纹理的一层 |

其余术语见[上级文档](../README.md#术语)。
