---
id: D9-RES-BLT
title: 位块传输与填充
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9PipeLock_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
---
# 位块传输与填充

D3D9 的位块传输入口在 `D3D9Resource.cpp`：`D3D9Blt`、`D3D9ColorFill`、`D3D9DepthFill`、`D3D9CaptureToSysMem` 与体、缓冲、纹理三个老式入口 `D3D9VolBlt`、`D3D9BufBlt`、`D3D9TexBlt`；mip 链生成是设备函数表的 `pfnGenerateMipSubLevels`（`D3D9State.cpp`）。运行时的 `GetRenderTargetData` 与 `StretchRect` 都落在驱动的 `pfnBlt` 入口。

## 职责

- 负责：资源之间与资源内部的像素拷贝、颜色与深度的矩形填充、渲染目标到系统内存的捕获、autogen mip 链的生成。
- 不负责：锁与上传，归[Lock 与上传](../lock/README.md)（`D9-RES-LOCK`）；呈现交帧（`pfnPresent`），归[窗口呈现](../../present/windowed/README.md)（`D9-PRES-WIN`）。

依赖（本模块没有 design.md，原因写在这里）：[资源与分配](../alloc/README.md)（`D9-RES-ALLOC`）。拷贝与填充的目的和源都是分配模块建出的资源与分配，`GetRenderTargetData` 的读回目的也是分配模块安置的 CPU 后备；资源无法创建时，本模块无法上板验证。

## Blt 的分流

`D3D9Blt` 先按 `D3DDDIARG_BLT.Flags` 拒掉不支持的变化（`SrcColorKey`、`DstColorKey`、镜像、`LinearToSrgb`、`Rotate`，返回 `E_NOTIMPL`，原因写一次后计数），再进 `D3D9CopyRectPipe` 按目的与源的形态分流：

| 目的 | 源 | 路 | 说明 |
|---|---|---|---|
| 系统内存资源（`GetRenderTargetData` 的形态） | 渲染目标 | CPU 读回：`resource_copy_region` 拷到单采样暂存资源，flush 后映射读出，按行拷进目的面的 CPU 后备（`D3D9CopyTextureToCpuDestination`）；源是主表面时改用 `blit` 拷进线性暂存纹理 | 要求目的与源同格式；读回等待见[Lock 与上传](../lock/README.md) |
| 有 gallium 资源的面 | CPU 后备（managed 上传源等） | 同尺寸经 `texture_subdata` 直接上传；尺寸不同先建临时纹理上传再 blit（`D3D9BlitCpuOnlySourceToTexture`）；目的是主表面时数据先进线性暂存纹理再 `blit` | 缩放由此支持；压缩与深度格式不适用 |
| 多采样源，目的换格式 | 多采样渲染目标 | 先 blit 解析到单采样临时资源，再转换 blit 到目的格式（`D3D9ResolveThenConvertPipe`） | 深度模板只解析深度 |
| 有 gallium 资源的面 | 有 gallium 资源的面 | 格式、尺寸、采样数不一致或深度模板时采用 `blit`；有一边是主表面时同尺寸拷贝也采用 `blit`；其余采用 `resource_copy_region` | 过滤器按 `Flags.Linear` 取线性或最近点；主表面的同尺寸拷贝取最近点 |

拷贝前后按需上传脏的 CPU 后备（`D3D9UploadSubResource`），拷贝目的的脏标记清除，autogen mip 置脏。

## 视频格式表面

四种视频格式（NV12、P010、YUY2、AYUV）报 `FORMATOP_OFFSCREENPLAIN`，这一位的定义是"The driver can stretch to and from and color fill surfaces of this format" [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/ns-d3dumddi-_formatop]。这种表面一份分配、每个平面一个别名（[资源与分配](../alloc/design.md)的"视频格式资源"），`Blt` 与 `ColorFill` 的一端是视频格式表面时不进上面的通用分流，在 `D3D9VideoBlt`、`D3D9VideoColorFill` 里按平面处理。读写之前在 3D 上下文上等表面的视频栅栏（解码可能还在写它）。

- `Blt`：只收两端是同一种视频格式、源与目标矩形同宽同高的拷贝，矩形要在表面内并对齐子采样（4:2:0 的 x、y、宽、高与 4:2:2 的 x、宽为偶数）。每个平面按自己的纹素框调一次 `resource_copy_region`。判定在 `D3D9VideoState.h` 的 `VideoBltVerdictOf`。其余组合写一行原因拒绝：一端不是视频格式表面（`not-a-video-pair`，含 YUV 到 RGB：这一组合要报 `FORMATOP_CONVERT_TO_ARGB` 才承诺 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-stretchrect]，本驱动不报，视频的换算在视频处理入口）、跨格式（`format`）、缩放（`stretch`）三种回 `E_NOTIMPL`，矩形越界或不对齐（`rect`）与子资源号越界回 `E_INVALIDARG`。
- `ColorFill`：对默认池的离屏表面"will work with all formats" [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-colorfill]。填充值 `D3DCOLOR` 是 A8R8G8B8，按全范围 RGB 换成 BT.601 限范围的 Y、Cb、Cr [推断]（原文没有写 YUV 表面的换算；Wine 的 `visual.c` 的 `color_fill_test` 注释写各家驱动的结果不同），按格式的通道次序排成每个平面的纹素值（`VideoFillPattern`：NV12 的 Y 与 Cb、Cr；P010 同上、10 位在高位；YUY2 的 Y0、U、Y1、V；AYUV 的 V、U、Y、A，A 取 `D3DCOLOR` 的 alpha）。矩形裁到表面的逻辑尺寸，按平面换成纹素框（边界向外取整），每个平面调一次 `clear_texture`。
- 日志：拒绝写 `video: Blt REJECT object=video format surface src=… dst=… reason=…` 与 `video: ColorFill REJECT …`，同一原因写一次；成功写一行详细行 `video: Blt ok …`、`video: ColorFill ok … plane0=… plane1=…`（纹素值的十六进制）。

## CPU 映射不了的主表面

主表面（`Flags.Primary` 的自建分配，分配级私有数据带 `RKG_ALLOC_PRIV_F_SCANOUT`）就绪后放光圈段 1；光圈段是系统内存，分配报 `CpuVisible = 1`，用户态现有的不可映射处理不动。panfrost 的 `resource_copy_region`（即 `util_resource_copy_region`，两边都映射）、`texture_map` 与 `texture_subdata` 都要 CPU 映射资源的 BO，对主表面必然失败；这几个 gallium 接口不返回错误，失败时目的面保持原样，运行时照样收到 `S_OK`。

旧显示路径时的板上实测：全屏主表面的两块分配在内核日志里是 `scanout primary: segment 2 only, not cpu visible`，对它们的 `D3DKMTLock2` 返回 0xC000000D（`STATUS_INVALID_PARAMETER`）。`d3d9probe -fsblack` 每帧读回的后备缓冲（`StretchRect` 后 `GetRenderTargetData`）与前缓冲（`GetFrontBufferData`）因此全为 0，而屏上是探针画的深灰。窗口模式的后备缓冲不是主表面，CPU 映射得了，读回不受影响。

前端建主表面时、以及 `OpenResource` 打开的分配映射不了时置 `D3D9Resource::cpu_invisible`（判定在 `D3D9Alloc.h` 的 `alloc_cpu_invisible` 与 `alloc_flags_cpu_invisible`，打开一侧的依据见[资源与分配](../alloc/design.md)的"CPU 映射的判定"一节），之后对它的像素读写由 GPU 完成，CPU 只映射线性暂存纹理。每一次拷贝走哪条路由 `D3D9Alloc.h` 的 `copy_route` 判定（调用点 `D3D9Resource.cpp` 的 `D3D9CopyRouteFor`）：

| 操作 | 两边都映射得了 | 有一边是主表面 |
|---|---|---|
| `Blt` 的同尺寸拷贝（`StretchRect`；`GetFrontBufferData` 由运行时把前缓冲拷进它建的暂存面） | `resource_copy_region` | `blit`（最近点） |
| 读回暂存资源的填充（`GetRenderTargetData`、读锁） | `resource_copy_region` | `blit` 拷进线性暂存纹理（`D3D9CreateLinearStaging`） |
| Lock | 读锁走读回，其余直接映射 | 读写锁都走读回；`Unlock` 时用 `blit` 写回锁过的区域 |
| 上传（`UpdateSurface` 一类、CPU 后备的上传） | `texture_subdata` | 数据先进线性暂存纹理，再 `blit` 到目的盒（`D3D9TextureSubdataViaBlit`） |
| `ColorFill` 的部分矩形 | `texture_subdata` 上传 | `clear_render_target` |

- `blit` 要求两边都是单采样的 2D 颜色面，源格式能采样、目的格式能作渲染目标（与 u_blitter 判定 blit 支持时查询的两项相同）。不满足时拒绝：`Blt` 返回 `E_NOTIMPL`，读锁返回 `E_FAIL`，日志按原因写一次。
- 拒绝时不退回 CPU 拷贝：CPU 拷贝对主表面必然失败且不回错，退回只会让目的面静默保持原样。
- 显示关闭或 `vop_mmu` 未就绪时，主表面走普通段 1 路径。前端不区分这两种情况，一律走 GPU；GPU 路径对映射得了的内存同样正确。
- 第一次改走 GPU 时日志写一行 `d3d9ddi: CPU-invisible surface copy goes through the GPU blit (first: what=… src=… dst=…; logged once)`，开发板日志据此确认这条路径生效。

## ColorFill、DepthFill 与 Clear

- `D3D9ColorFill` 经 `D3D9ClearColorPipe`：整面经 `clear_render_target`，部分矩形经 `texture_subdata` 上传（`D3D9ClearColorRectUpload` 按目的格式打包整行），上传不成退渲染口清。清除色按 `D3DRS_SRGBWRITEENABLE` 做线性到 sRGB 的转换（`D3D9ColorToPipe`）。
- `D3D9DepthFill` 经 `D3D9ClearDepthPipe` 调 `clear_depth_stencil`，深度值按 24 位定点换算（`Depth / 16777215.0f`）。
- `pfnClear` 按清除标志遍历当前绑定的渲染目标与深度模板（绑定由 `pfnSetRenderTarget`、`pfnSetDepthStencil` 记录在设备对象），支持矩形列表；颜色与深度共用上面的两条清屏管线。

## 老式入口与 mip 生成

- `D3D9TexBlt`：系统内存纹理整链对齐 managed 上传形态时经 `D3D9UploadManagedTextureData`，其余经 `D3D9CopyRectPipe`。
- `D3D9BufBlt`：缓冲之间的区间拷贝，GPU 侧经 `resource_copy_region`（`D3D9CopyBuffer`）。
- `D3D9VolBlt`：系统内存体纹理对齐时经 `D3D9UploadVolumeTextureData`，其余经 `resource_copy_region` 的体拷贝（`D3D9CopyVolumePipe`）。
- `pfnGenerateMipSubLevels`：autogen 资源先上传第 0 级，再经 `util_gen_mipmap` 生成整链，过滤按 `D3DDDITEXF_POINT` 取最近点、其余取线性；完成后清 autogen 脏标记。

## 与呈现的关系

`GetRenderTargetData` 经 `pfnBlt` 的 CPU 读回分支读出渲染目标本身，与呈现共用读回前的 flush 次序（日志行 `d3d9 flush label=D3D9 resource readback`）；呈现交帧的规则见[窗口呈现](../../present/windowed/README.md)。

## 测试

- 主表面的拷贝路线有 PC 单测（注册在 mesa `src/panfrost/lib/kmod/meson.build` 与 `src/gallium/frontends/d3d10umd/meson.build`，x64 主机档运行）：
  - `D3D9Alloc_test.cpp` 第 9 组：`alloc_cpu_invisible` 按 `d3d9probe -fsblack` 的开发板实测形态逐个输入（主表面 `0x00018881` 映射不了；窗口后备缓冲 `0x00001081`、离屏渲染目标 `0x00000081`、运行时暂存面 `0x00000000` 映射得了）；`copy_route` 按探针每帧三次拷贝的两边形态输入，五种拒绝原因逐个输入，两边各 7 个属性全组合对照参考式。
  - `D3D9PipeLock_test.cpp` 第 3 组：真实的 `pfnBlt` 入口加 pipe 替身。源是主表面时同尺寸 `Blt` 调 `blit` 一次、不调 `resource_copy_region`，源盒是开发板实测的 928,508 起 64×64；源是窗口后备缓冲时照旧调 `resource_copy_region`。
- 视频格式表面：`D3D9VideoState_test.cpp` 第 28 组核对填充值（黑、白、红与半透明的 `D3DCOLOR`，四种格式各平面的字节）与 `Blt` 的判定（同格式同尺寸、偏移、缩放、跨格式、一端是 RGB、矩形不对齐子采样）。
- 其余分流判定依赖 gallium 资源与池的组合，收在 `D3D9Resource.cpp` 内部，没有 PC 单测。
- 开发板：`Blt` 的标志拒绝与窗口读回由探针子命令验证（`-clear` 的后备缓冲读回比对、`-reclaim` 的 `rc_read` 经过本路径）；全屏主表面的读回由 `d3d9probe -fsblack` 的 `fb_source`（后备缓冲正中 64×64 经 `StretchRect` 与 `GetRenderTargetData` 读回）与 `fb_front`（`GetFrontBufferData` 的 9 个点）判定，期望每帧都是深灰（32,32,32）。

## 排障

| 现象 | 原因 | 处理 |
|---|---|---|
| `Blt` 返回 `E_NOTIMPL`，日志有 `unsupported D3D9 blit … colorkey-transform-not-implemented` | 携带色键、镜像、sRGB 变换或旋转的位块传输 | 程序实际用到的形态记录在形态日志，按形态补实现时以它为清单 |
| `GetRenderTargetData` 读回内容不是刚画的 | 读回前没有等到 GPU 完成 | 看日志里 `D3D9 resource readback` 的 flush 行与[Lock 与上传](../lock/README.md)的读回等待说明 |
| `ColorFill` 部分矩形后画面颜色不对 | 清除色的 sRGB 转换与目的格式不一致 | 核对 `D3DRS_SRGBWRITEENABLE` 与目的格式是否为 sRGB 变体 |
| 全屏时 `StretchRect` 后的 `GetRenderTargetData` 与 `GetFrontBufferData` 读回全为 0，调用都返回成功，屏上画面正确；日志有 `D3DKMTLock2 failed (nt=0xC000000D, handle=…)` 与 `util_resource_copy_region: mapping src-texture failed` | 读回走了 CPU 拷贝。`handle` 是主表面的分配句柄，内核日志里它是 `scanout primary: segment 2 only, not cpu visible`，`Lock2` 被拒 | 主表面要带 `cpu_invisible` 改走 `blit`（见"CPU 映射不了的主表面"）。看日志有没有 `CPU-invisible surface copy goes through the GPU blit`；没有时核对建资源行 `-> own-allocation` 与 `Flags.Primary` |
| `copy refused owner=d3d9-copy reason=<原因> what=<调用点> src=… format=… target=… samples=… cpu_invisible=… dst=…` | 有一边是主表面，而这一对资源 `blit` 不支持。原因名：`not-2d`、`multisampled`、`depth-stencil`、`block-compressed`、`format-not-rt-or-sampler`；`no-pipe-blit` 表示屏没有 `blit` 入口 | 按行里两边的格式、目标与采样数查应用的哪一次拷贝；`what` 是 `copy-rect`（Blt）、`readback`（读回与读锁）、`lock-writeback` 或 `upload` |
| `upload refused owner=d3d9-copy reason=box-not-one-layer` 或 `upload failed owner=d3d9-copy reason=staging-create` | 向主表面上传的盒子不是单层，或线性暂存纹理无法创建 | 看行里的盒子与尺寸；无法创建时同时看设备是否已移除 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp` | `D3D9Blt`、`D3D9CopyRectPipe` 及各分支、`D3D9VideoBlt`、`D3D9VideoColorFill`、`D3D9ColorFill`、`D3D9DepthFill`、`D3D9Clear`、`D3D9CaptureToSysMem`、`D3D9TexBlt`、`D3D9BufBlt`、`D3D9VolBlt`；主表面的拷贝路线 `D3D9CopyRouteFor`、`D3D9BlitBox`、`D3D9CreateLinearStaging`、`D3D9TextureSubdataViaBlit` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h` | `alloc_cpu_invisible`、`copy_route`、`copy_refuse_name`（主表面拷贝路线的纯判定） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp`、`D3D9PipeLock_test.cpp` | 上述判定与 `pfnBlt` 接线的单测 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp` | `D3D9GenerateMipSubLevels`（`util_gen_mipmap`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）
被依赖：[呈现与全屏](../../present/README.md)（`D9-PRES`）
<!-- docs-tree:deps:end -->

## 本目录的文件

只有本文件。
