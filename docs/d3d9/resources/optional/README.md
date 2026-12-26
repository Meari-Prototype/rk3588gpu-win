---
id: D9-RES-OPT
title: 可选资源入口
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ResOpt.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ResOpt_test.cpp
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 可选资源入口

D3D9 的四个可选资源入口：`UpdateSubresourceUP`（把调用方的系统内存写进资源）、`Discard`（丢弃提示）、`SetConvolutionKernelMono`（单色卷积核）与 `ComposeRects`（一位表面的按位合成）。

四个入口的判定只有一份，在 `D3D9ResOpt.h`：目的框与源字节数、丢弃的子资源范围、卷积核的宽高、按位合成的参数。入口只把 `D3DDDI` 的结构换成判定入参，再按结论写入或返回错误码。`UpdateSubresourceUP` 与 `Discard` 与 D3D11 一侧的 `ResourceUpdateSubResourceUP`、`Discard11_1` 同一口径。后两个是 D3D9Ex 的可选能力，本驱动不报相关的格式与能力位，理由见下文"一位格式与单色卷积为什么不做"。

## 职责

| 项 | 做什么 |
|---|---|
| 系统内存上传 | `UpdateSubresourceUP` 把 `pSysMemUP` 写进 `SubResourceIndex` 指的子资源。有 pipe 资源的纹理经 `texture_subdata`、缓冲经 `buffer_subdata`；只有 CPU 存储的资源按行距逐行拷进它的系统内存 |
| 丢弃 | `Discard` 收下不做、回 `S_OK`。丢弃是提示，被丢的内容本来读不得，留着不清也满足规格 |
| 单色卷积核 | `SetConvolutionKernelMono` 在宽高为 1×1～7×7 时记进设备对象、回 `S_OK`。采样不使用它，因为能力位没有报 |
| 按位合成 | `ComposeRects` 核对两个资源句柄、矩形数与操作后写一行原因、回 `E_NOTIMPL`。一位格式不报，一位合成没有实现 |

## 谁会调这四个入口

- D3D9 的 `UpdateSubresourceUP` 与 `Discard` 是给 10Level9 层用的入口（功能等级 9_x 的 D3D11 设备经它落到 D3D9 驱动接口）。本驱动的 D3D11 驱动接口自己支持功能等级 9_3，9_3 设备不经 10Level9 层：开发板实测（驱动包 30.26.1212.1519，ARM64、x64、x86）`d3d9probe -ropt` 的 `ID3D11DeviceContext::UpdateSubresource` 落到 D3D11 一侧的 `ResourceUpdateSubResourceUP`，用户态驱动日志没有 `D3D9 UpdateSubresourceUP` 与 `D3D9 discard` 行。所以这两个 D3D9 入口在本驱动上没有调用方，按规格保留实现，由单测覆盖判定；探针用 9_3 设备与 WARP 对照这两个调用的结果，见 [testing.md](testing.md)。
- `ComposeRects` 与 `SetConvolutionKernelMono` 是 D3D9Ex 的 API（`IDirect3DDevice9Ex::ComposeRects`、`SetConvolutionMonoKernel`），应用调 D3D9Ex API、运行时转调 DDI 入口。`ComposeRects` 的源与目的必须是 `D3DFMT_A1`（"The source and destination surfaces must be created with the `D3DFMT_A1` format" [参考: ext-src\ms-ddi-d3d9-mpo-opt\api\nf-d3d9-idirect3ddevice9ex-composerects.md:120-121]），本驱动的格式表没有这个格式，正常使用中合成到不了驱动 [推断]。
- 卷积核是像素状态的一部分："The filter specified by this method is recorded in state blocks as a part of `D3DSBT_PIXELSTATE`" [参考: ext-src\ms-ddi-d3d9-mpo-opt\api\nf-d3d9-idirect3ddevice9ex-setconvolutionmonokernel.md:95]。运行时应用状态块时可能把卷积核再送一次，入口因此按"收下、返回成功"处理：设备入口的失败码会留成设备错误，下一次 `Present` 直接交给应用，见[窗口呈现](../../present/windowed/README.md)的"应用的 Present 没到驱动"。

## 一位格式与单色卷积为什么不做

两者是 D3D9Ex 的可选能力，本驱动都不报：

- `D3DFMT_A1`（118）不在格式表里 [SDK: shared/d3d9types.h:1469]，`CheckDeviceFormat` 与 `CreateTexture` 对这个格式都不通过。
- `TextureFilterCaps` 不置 `D3DPTFILTERCAPS_CONVOLUTIONMONO`（0x00040000）[SDK: shared/d3d9caps.h:459]。

理由：报告能力位就要实现一位纹理的存储与采样（CPU 存储、供采样用的 R8 影子纹理）以及按位合成，卷积采样还要进着色器翻译；一位表面只在 D3D9Ex 有，应用与系统组件都不依赖它。

依据：

- 微软的 D3D9On12 把 `SetConvolutionKernelMono` 与 `ComposeRects` 都实现为回 `E_NOTIMPL` [参考: ext-src\ms-d3d9on12\D3D9On12\src\9on12DDIStub.cpp:181-204]。
- DXVK 不报 `D3DPTFILTERCAPS_CONVOLUTIONMONO`，能力表里这一项是注释掉的 [参考: ext-src\dxvk\src\d3d9\d3d9_adapter.cpp:577]。
- Wine 的 `d3d9_device_SetConvolutionMonoKernel` 与 `d3d9_device_ComposeRects` 都回 `E_NOTIMPL` [参考: ext-src\wine-d3d9\d3d9-device.c:4151-4171]。
- Windows 上 NVIDIA 的原生 D3D9 驱动也不报这两项：电脑上 `d3d9probe -ropt` 在 NVIDIA GeForce RTX 4070 SUPER 上记录 `convmono=0`、`check_a1=0x8876086a`（`D3DERR_NOTAVAILABLE`）、`conv_1x1`、`conv_7x7` 与 `create_a1` 都是 `0x8876086c`（`D3DERR_INVALIDCALL`），同一次运行的 `TestCooperativeLevel` 回 0。
- 同样不报能力位的先例是 D3D11 一侧的最小值与最大值过滤（[最小值与最大值过滤](../../../d3d11/optional/minmax-filter/README.md)）。

两层返回码不同，不要混用：

- 上面 NVIDIA 的 `D3DERR_INVALIDCALL` 是应用层（`d3d9.dll` 与驱动在 API 层）的返回码，这些调用没有进 DDI；`TestCooperativeLevel` 回 0 说明没有留下设备错误。
- DDI 层的入口按 DDI 的约定回答：`SetConvolutionKernelMono` 在 1×1～7×7 的范围内回 `S_OK`，`ComposeRects` 在参数合格时回 `E_NOTIMPL` 并写原因。两个入口的完整返回码表见 [reference.md](reference.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 资源的建毁、子资源与分配、系统内存副本与行距 | [资源与分配](../alloc/README.md) |
| `Lock`/`Unlock` 的映射、脏标记与绘制前的那一次上传 | [Lock 与上传](../lock/README.md) |
| 资源之间的拷贝与填充（`Blt`、`ColorFill`、`BufBlt` 一族） | [位块传输与填充](../blt/README.md) |
| D3D11 一侧的同名入口 `ResourceUpdateSubResourceUP` 与 `Discard11_1` | [上传与销毁](../../../d3d-umd/resources/resources-upload/README.md) |
| 设备丢失与移除的状态机 | [设备与状态](../../device/README.md) |
| 函数表的填表、处置与未实现计数 | [设备创建](../../device/create/README.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯逻辑：目的框与源字节数、丢弃的子资源范围、卷积核宽高、按位合成参数 | `D3D9ResOpt.h` 的 `UpdateUpPlan`、`DiscardRangeOk`、`ConvKernelOk`、`ComposeRectsArgsOk` |
| 四个入口 | `D3D9Resource.cpp` 的 `D3D9UpdateSubresourceUP`、`D3D9Discard`、`D3D9SetConvolutionKernelMono`、`D3D9ComposeRects` |
| 目的框与几何：缓冲的字节数放在 `width`，块压缩按 4×4 的块 | 同文件的 `D3D9UpGeometryFor`、`D3D9UpCopyToCpu` |
| 子资源号到级与面 | `D3D9Private.h` 的 `D3D9PipeMipLevel`、`D3D9PipeLayer` |
| 每像素与每块的字节数、行距与行数 | 同文件的 `D3D9FormatBytesPerPixel`、`D3D9FormatBlockSize`、`D3D9FormatRowPitch`、`D3D9FormatRowCount` |
| 纹理上传与 CPU 映射不了时的暂存 | 同文件的 `D3D9TextureSubdata`、`D3D9TextureSubdataViaBlit` |
| 卷积核的存放 | `D3D9Private.h` 的 `D3D9Device::conv_kernel_width`、`conv_kernel_height` |
| 处置表 | `D3D9FuncTable.h` |
| 单测 | `D3D9ResOpt_test.cpp`，注册在 `src/panfrost/lib/kmod/meson.build` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 日志 `UpdateSubresourceUP rejected owner=d3d9 reason=resource-not-known … -> E_INVALIDARG` | 资源句柄不是本驱动建出的资源 | 看行里的 `resource=`、`sub=`、`flags=` | 资源要在本设备上建；跨设备或运行时已释放的句柄会被拒 |
| 日志 `UpdateSubresourceUP rejected owner=d3d9 reason=subresource-out-of-range …` | `SubResourceIndex` 不小于该资源的子资源数 | 看行里的 `sub=` 与 `sub_count=` | 换用存在的子资源号；子资源号是面号乘 mip 级数加 mip，带 mip 的立方体贴图每面占 `mip_levels` 个子资源号 |
| 日志 `UpdateSubresourceUP rejected owner=d3d9 reason=box-order`、`box-range` 或 `block-align` | 目的框的次序、范围或块对齐不合 | 看行里的 `box=`、`size=` 与 `format=` | 按子资源的尺寸改框；压缩格式的框要落在 4×4 的块边界上 |
| 日志 `UpdateSubresourceUP unsupported owner=d3d9 reason=no-destination-storage … -> E_NOTIMPL` | 子资源既没有 pipe 资源也没有系统内存副本 | 看行里的 `format=`、`pool=`、`user_memory=` | 这种子资源没有可写的存储；资源创建路径的问题，见[资源与分配](../alloc/README.md) |
| 日志 `Discard rejected owner=d3d9 reason=subresource-range` | 首子资源与个数超出资源的子资源表 | 看行里的 `first=`、`count=`、`sub_count=` | 运行时与驱动对子资源数的理解不一致；按资源的子资源数改范围 |
| 日志 `ComposeRects unsupported owner=d3d9 … reason=D3DFMT_A1 is not reported, one-bit composition is not implemented -> E_NOTIMPL` | 参数合格，但一位格式没有报、一位合成没有实现 | 看行里的两个资源的 `format=`、`pool=` 与 `rects=` | 不是故障：本驱动不做一位合成；应用侧在 `CreateTexture` 时已获得"格式不支持" |
| 日志 `SetConvolutionKernelMono rejected owner=d3d9 reason=kernel-size …` | 宽高不在 1～7 | 看行里的 `width=`、`height=`、`valid=` | 卷积核的宽高由 API 限定在 1×1～7×7；超出即参数错误 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）
被依赖：[呈现与全屏](../../present/README.md)（`D9-PRES`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四个入口的判定次序、三类目的、子资源号与锁、设计选择。
- [reference.md](reference.md)：入参与取值、日志行与返回码。
- [testing.md](testing.md)：单测、函数表计数、探针与开发板判据。

## 术语

| 术语 | 定义 |
|---|---|
| 目的框 | 上传要写的子资源区域（`D3DDDIBOX`）；`BoxValid` 为 0 时是整个子资源 |
| 源字节数 | 按行距与层距计算出的这一框实际读到的字节数 |
| 丢弃 | 告诉驱动这块内容不再需要的提示；丢弃之后、再写之前的读没有定义 |
| 单色卷积核 | 一位纹理采样时用的一组权重，宽高 1×1～7×7 |
| 按位合成 | 按矩形把一张一位表面的位以复制、或、与、非合成到另一张 |

其余术语见[上级文档](../README.md#术语)。
