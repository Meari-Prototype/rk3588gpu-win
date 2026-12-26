---
id: D3D-PRES-BLT
title: blit 交换链
paths:
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/panfrost/present_kit/pan_present_kit_nir.h
  - mesa:src/panfrost/present_kit/pan_present_kit.c
  - mesa:src/panfrost/present_kit/pan_present_kit.h
  - mesa:src/gallium/frontends/d3d10umd/common/PresentKit.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/PresentKit.h
  - mesa:src/panfrost/present_kit/pan_present_kit_cs.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
---
# blit 交换链

本模块处理窗口程序的 BitBlt 交换链：源是 BitBlt 模型后备缓冲、有窗口、尺寸与格式都满足、拷贝程序已建好并登记时，每帧由 GPU 拷到窗口的重定向表面；其余帧有目的资源时先拷到目的，没有目的时把后备缓冲读回、用 GDI 画到窗口。多重采样的后备缓冲先由驱动解析进自己的一份线性中转分配，再把那份分配交给同一个 GPU 交帧。

## 职责

| 项 | 做什么 |
|---|---|
| GPU 交帧的选路 | 纯函数按窗口、客户区尺寸、格式、源布局、关闭开关与拷贝程序状态定路线，并给出第一个不满足的原因（`UmdPolicy.h` 的 `DecidePresentRoute`、`PresentBltGpuFormatOk`、`PresentBltGpuSourceOk`） |
| GPU 交帧 | `PresentCbSubmit`（Blt 路）交 `pfnPresentCb`；内核按上下文里的登记，在应用队列上执行拷贝流 |
| 有目的资源的帧 | 同格式同采样数用 `resource_copy_region`，否则用 `pipe->blit`，拷完即止 |
| GDI 读回 | 读回后备缓冲（`B8G8R8A8`、`R8G8B8A8` 两族与 `R10G10B10A2`），重打包后 `StretchDIBits` 到窗口 |
| `pfnBlt` | 两个子资源之间拷贝、格式转换与拉伸；任一端是 AFBC 时采用 GPU blit；不支持的如实回错 |
| 多重采样的帧 | 源是多采样后备缓冲、拿不到 KMT 分配句柄时，按源的格式与尺寸解析进驱动自己的一份线性中转分配，再交那份分配的句柄（`DxgiFns.cpp` 的 `PresentResolve`、`Resource.cpp` 的 `ResourceCreatePresentResolve`） |
| 拷贝程序 | 用户态预先编好的三套计算着色器、六个描述符与三段 CSF 模板流（普通、红蓝交换、10 位缩 8 位）；模板流经 Escape 登记给交帧用的上下文，内核在呈现的 DMA 缓冲里 `CALL` 它 |

- 每帧选路：`_Present` 先按源标志、窗口、客户区尺寸与格式判 BitBlt 模型帧，再读关闭开关；开关开着才让 `d3d10umd_present_kit` 懒建并登记，成功后才交 `pfnPresentCb`。其余帧照旧走 GDI 读回。软件档（softpipe）不编这份文件，行为与没有它时相同。
- 着色器怎么建、参数块与描述符的布局见 [design.md](design.md) 的"D3D-PRES-BLT-NIR NIR 构造"与"D3D-PRES-BLT-KIT 编译与上载"两节，以及 [reference.md](reference.md) 的"拷贝程序：参数块与描述符"一节。
- 三类交换链各走哪条路见 [flip 与合成交换链](../flip-swapchain/README.md)。本模块只写 BitBlt 交换链的两条路。
- BitBlt 交换链的六项选路条件见 [design.md](design.md) 的"GPU 交帧的选路"。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| GPU 交帧的选路 | `D3D-PRES-BLT-SEL` | 六项条件、第一个不满足的原因、关闭开关三处的次序 | `UmdPolicy.h` 的 `DecidePresentRoute`、`PresentBltGpuFormatOk`、`PresentGpuReasonName`、`BLTGPU_SWITCH` 与 `EvaluateProcessSwitch`；`DxgiFns.cpp` 的 `_Present`（调用点）、`BltGpuSwitchOn`与 `d3d10umd_present_gpu_report_totals` |
| GDI 读回 | `D3D-PRES-BLT-GDI` | 取窗口、判格式、有界等待、重打包、画到窗口 | `DxgiFns.cpp` 的 `PresentGdiBlt`、`PresentContextWindow`；`SharedSync.cpp` 的 `PresentSyncBeforePresentCb`；`UmdPolicy.h` 的 `Rgb10A2ToBgrx`、`DecideGdiMiss` |
| `_Blt` | `D3D-PRES-BLT-BLIT` | 两个子资源之间的拷贝、格式转换与拉伸 | `DxgiFns.cpp` 的 `_Blt`、`_Blt1` |
| 多重采样的解析路线 | `D3D-PRES-BLT-MSAA` | 多采样源的选路、线性中转分配的建法、解析与交那份分配的句柄 | `UmdPolicy.h` 的 `DecidePresentRoute`（`src_samples`、`src_has_allocation` 与 `PRESENT_ROUTE_RESOLVE_CB`）；`DxgiFns.cpp` 的 `PresentResolve`、`PresentCbSubmit` 的 `src_allocation`；`Resource.cpp` 的 `ResourceCreatePresentResolve` |
| NIR 构造 | `D3D-PRES-BLT-NIR` | 用 NIR 手写三个变体：参数块当 UBO 0 读、一次 4 个像素、红蓝交换与 10 位缩 8 位 | `src/panfrost/present_kit/pan_present_kit_nir.h` 的 `PresentKitBuildNir`、`PresentKitNirLoadUbo`、`PresentKitNirLoadVa`、`PresentKitNirShrink10`；`pan_present_kit.c` 的 `pan_present_kit_compile` 里取 NIR 选项与调用 `PresentKitBuildNir` 的部分 |
| 编译与上载 | `D3D-PRES-BLT-KIT` | 调用 panfrost 的编译链、核对参数块落进推入常量，排布、上载与释放那段设备分配 | `pan_present_kit.c` 的 `kit_compile`、`pan_present_kit_compile` 与 `pan_present_kit_layout`（两个前端共用）；`PresentKit.cpp` 的 `pk_upload_open`、`PresentKit_Create`、`PresentKit_Destroy` |
| 模板流与登记 | `D3D-PRES-BLT-TPL` | 三段 CSF 模板流、参数指针的取法、经 Escape 登记给交帧用的上下文 | `pan_present_kit_cs.h` 的 `PresentKitCsBuild`；`pan_present_kit.c` 的 `pan_present_kit_layout`、`pan_present_kit_fill_reg`；`PresentKit.cpp` 的 `PresentKit_RegisterOwner`；`Device.cpp` 的设备表与 `d3d10umd_present_kit`；`PresentKitScreen.h` 的 `PresentKitStepFor` |

## 支持范围

| 项 | 范围 | 依据 |
|---|---|---|
| 采用 GPU 交帧的源格式 | `B8G8R8A8` / `R8G8B8A8` 两族（含 SRGB 变体）与 `R10G10B10A2_UNORM` | `UmdPolicy.h` 的 `PresentBltGpuFormatOk` |
| 采用 GPU 交帧的源布局 | 线性（含线性 10 位）；AFBC 源落 GDI 读回 | `UmdPolicy.h` 的 `PresentBltGpuSourceOk` |
| 10 位源 | 拷贝程序的第三个变体把 10 位缩成 8 位，按参数块的目的字节序写 BGRA 或 RGBA；采用这条路要三个变体都建好、登记成功 | `pan_present_kit_nir.h`、`pan_present_kit.c` |
| 多重采样的源 | 采样数大于 1、没有 KMT 分配句柄的源走解析路线：解析进单级单层单采样、行距 256 字节对齐的线性中转分配之后交帧。板上是 4 倍多重采样的窗口后备缓冲（`R8G8B8A8_UNORM_SRGB` 184x161，开发板实测） | `UmdPolicy.h` 的 `DecidePresentRoute`；`DxgiFns.cpp` 的 `PresentResolve`；`Resource.cpp` 的 `ResourceCreatePresentResolve` |
| 关闭开关 | 环境变量 `RK_UMD_BLTGPU` 恰好为 `"0"`、`C:\rock5t\rk_umd_bltgpu_off.txt`、DLL 同目录的 `rk_umd_bltgpu_off.txt`，任一处在即整进程退回 GDI 读回 | `DxgiFns.cpp`、`UmdPolicy.h` |
| 内核侧 Blt | 登记过的普通上下文采用 GPU 拷贝；空上下文（开机与 GDI 路径）由 CPU 在之后的空提交里完成；没登记的普通上下文回 `STATUS_NOT_SUPPORTED` | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 软件档 | 不编拷贝程序，Blt 帧照旧由 CPU 读回后用 GDI 画 | `meson.build` |

- 1080p 窗口每帧 CPU 耗时 13.2 ms（采用 GPU 交帧）；放关闭文件退回 GDI 读回时 55.0 ms（开发板实测）。
- 新显示路径（GPU 内核驱动直接驱动显示）上 256 与 1080p 窗口各 120 帧都走 `path=gpu_copy_present_cb`，内核每帧一次 `(present blt)` 提交，屏幕取点正确（开发板实测）。
- 多重采样的交换链（4 倍）走 `path=resolve_present_cb`：解析进驱动自己的中转分配再交帧。主机单测覆盖选路与两条路线的对照（[testing.md](testing.md) 的第 53 节），上板判据见同一文件的"开发板验证记录"。
- 限制：10 位源走转换模板的那条路线未上板。`R10G10B10A2` 的后备缓冲在拷贝程序没建好或关闭开关开着时照旧落 GDI 读回，逐像素缩位后画面正确。AFBC 源的 BitBlt 帧不采用 GPU 交帧，落 GDI 读回。

## 边界

| 不管什么 | 归谁 |
|---|---|
| flip 模型、合成交换链与 dwm 的帧 | [flip 与合成交换链](../flip-swapchain/README.md) |
| 主表面与切换显示模式 | [主表面与切换显示模式](../primary-mode/README.md) |
| 建资源时选分配路径（`MISC_SHARED`、`BIND_PRESENT`） | [跨进程共享资源](../../resources/shared-resources/README.md) |
| CPU 访问前的屏障 | [跨进程共享资源](../../resources/shared-resources/README.md) |
| 内核侧 `DxgkDdiPresent` 的 Blt 与颜色填充 | [blit 与颜色填充类 Present](../../../display/present/blt-present/README.md) |
| 设备移除后向运行时上报 | [设备丢失](../../gallium/device-lost/README.md) |

## 依赖与被依赖

- 依赖：panfrost 的 `resource_copy_region`（CPU 拷贝）与 `pipe->blit`；1.0～1.3 表下运行时给的窗口句柄在 `pDXGIContext` 指向的内核呈现结构里，1.4 起的表下 `pDXGIContext` 是序号、取不到窗口（开发板实测，见 [platform.md](platform.md)）；[跨进程共享资源](../../resources/shared-resources/README.md)的屏障；分页队列与设备回调表（申请、映射、驻留与加锁拷贝程序那段分配）。
- 被依赖：[flip 与合成交换链](../flip-swapchain/README.md)的最后处理走本模块的 GDI 读回。

## 代码位置

| 内容 | 位置 |
|---|---|
| `_Present` 的路线与分支 | `DxgiFns.cpp` 的 `_Present` |
| 有目的资源的拷贝 | 同文件的 `_Present` 里，`hDst` 非零的分支 |
| GDI 读回 | 同文件的 `PresentGdiBlt` |
| 选路、关闭开关与"没选中"的日志 | 同文件的 `BltGpuSwitchOn`（经 `ReadProcessSwitch` 读一次）、`d3d10umd_present_gpu_report_totals`；纯函数在 `UmdPolicy.h` 的 `DecidePresentRoute`、`PresentBltGpuFormatOk`、`PresentBltGpuSourceOk`、`EvaluateProcessSwitch`（开关描述 `BLTGPU_SWITCH`，`ProcessSwitchSpec`） |
| `_Blt` 与 11.1 表的 `Blt1` | 同文件的 `_Blt`、`_Blt1` |
| 着色器的 NIR 构造 | `src/panfrost/present_kit/pan_present_kit_nir.h` 的 `PresentKitBuildNir`、`PresentKitNirLoadUbo`、`PresentKitNirLoadU32`、`PresentKitNirLoadVa`、`PresentKitNirShrink10`；`pan_present_kit.c` 的 `pan_present_kit_compile` 里调用处 |
| 编译、排布与上载（着色器、描述符与释放） | 共用的 `src/panfrost/present_kit/pan_present_kit.c` 的 `kit_compile`、`pan_present_kit_build`（接口 `pan_present_kit.h`）；本前端的 `PresentKit.cpp` 的 `pk_upload_open`、`PresentKit_Create`、`PresentKit_Destroy`，接口在 `PresentKit.h` |
| 三段模板流（编、排布、上载） | `src/panfrost/present_kit/pan_present_kit_cs.h` 的 `PresentKitCsBuild`；`pan_present_kit.c` 的 `pan_present_kit_build` |
| 登记给交帧用的上下文（Escape `0xC41`，第 2 版） | 载荷由 `pan_present_kit.c` 的 `pan_present_kit_fill_reg` 填；`PresentKit.cpp` 的 `PresentKit_RegisterOwner` 发 Escape |
| 每设备的懒建、登记与销毁 | `Device.cpp` 的小表与 `d3d10umd_present_kit` 调用点 |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 排障

现象、原因、怎么查与处理见 [troubleshooting.md](troubleshooting.md)。三条结论先写在这里：

- 拷贝程序只在 panfrost 屏、Mali-G610 上建；软件档与别的架构不建，呈现路径照旧走 GDI 读回。
- 建失败、分配失败或登记失败时日志写一次原因，之后不再重试，画面与耗时回到没有拷贝程序时的水平。
- 没有采用 GPU 交帧时，日志 `PresentGpu #n: not selected:` 写第一个不满足的原因与窗口、尺寸、格式、开关、拷贝程序状态；设备销毁时 `PresentGpu totals` 写各原因的计数。
- 多重采样的帧走 `path=resolve_present_cb`：`PresentResolve #n:` 写中转分配的尺寸、格式与分配句柄，之后照常 `PresentCb(blt)`（源分配是中转分配）。这条路走不了时落 GDI 读回，`PresentResolve #n: not staged (<原因>):` 写原因（改名之前的包写 `not resolved:`）。同一条中转路线另收 AFBC 源与 FP16 源（dwm 的桌面复制交换链），每种原因第一次写 `PresentStage #n:`。
- 登记失败的日志行在电脑上看不到：电脑的软屏无法创建拷贝程序，走不到发 Escape 那一步。电脑上只能复现"没建出来"的退回分支，办法见 [testing.md](testing.md) 的"电脑上复现建与退回"。

## 本目录的文件

- [design.md](design.md)：六个微模块的流程、设计选择与没实现的部分。
- [reference.md](reference.md)：日志行与开关，拷贝程序的参数块、两个描述符与登记的布局。
- [platform.md](platform.md)：运行时与内核一侧对 Blt 帧的规则。
- [testing.md](testing.md)：单元测试、探针、拷贝程序怎么测、电脑上复现建与退回、开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：现象、原因、怎么查、处理。
