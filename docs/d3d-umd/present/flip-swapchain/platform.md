# flip 与合成交换链的外部规则

这里写 D3D 运行时、dwm 与 Mali-G610 一侧的规则。本项目的做法见 [README.md](README.md) 与 [design.md](design.md)。

## D3D 运行时与 DXGI

呈现标志位、目的资源、`pDXGIContext`、交帧回调的入参、轮换方向、函数表版本与同步间隔的去向，见 [D3D 运行时 › 呈现与交换链的 DDI 规则](../../../external/d3d-runtime/present-ddi.md)。

| 规则 | 内容 | 依据 |
|---|---|---|
| 呈现旋转 | 屏幕方向的旋转由系统合成完成；内核驱动对带旋转标志的呈现返回不支持 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 交帧回调的返回值 | 文档列 `S_OK`、`E_OUTOFMEMORY`、`E_INVALIDARG` | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dxgiddi/nc-dxgiddi-pfnddxgiddi_presentcb] |

## dwm 与应用

| 规则 | 内容 | 依据 |
|---|---|---|
| dwm 交 IDD 的帧 | `Flags=0x2`、`FlipInterval=1`、`hDst=0`、源 `MiscFlags=0x2`、`BindFlags=0xa8`，三块缓冲每帧轮换 | 开发板实测 |
| dwm 收到交帧才取帧 | 驱动交帧之后，dwm 才打开应用的后备缓冲；同一测试不交帧时 dwm 一块都没打开 | 开发板实测 |
| hwnd flip 模型 | 到驱动是 `Flags=0x1`（Blt 类）、`hDst=0`，源 `0x20002 / 0xa8`，`pDXGIContext` 里有窗口 | 开发板实测 |
| 合成交换链 | 到驱动也是 `Flags=0x1`、`hDst=0`，源 `0x20002 / 0xa8`，`pDXGIContext` 里没有窗口 | 开发板实测 |
| hwnd BitBlt 模型 | 源 `MiscFlags=0x8`（丢弃内容）、`BindFlags=0xa0`，不共享 | 开发板实测 |
| dwm 自己的 Blt 帧 | 源 `0x2 / 0xa8`，没有 `DISPLAYABLE_SURFACE`，没有窗口，内容由 dwm 经共享句柄读 | 开发板实测 |
| 2.6 接口下的共享面帧 | dwm 经 `pfnPresent1` 交 `0x2 / 0xa8` 的共享面（1024×1024，`SurfacesToPresent=1`、`hDst=0`、`Flags=0x1`），`pDXGIContext` 是 1、2、3 这样的序号；驱动不交回调时任务栏不出、新窗口不上屏，dwm 仍在响应，叠加呈现仍然交出 | 开发板实测 |
| `pfnPresent1` 一次带多个面 | 2.6 接口下 LogonUI 的一次 `pfnPresent1` 带 2 个或 3 个共享面（源 `0x2 / 0xa8`）：`hDst=0`、`dstSub=0`、`DirtyRects=0`、`Flags=0x1`、`FlipInterval=0`、`pDXGIContext=1`；dwm 每次带 1 个面。多个面不限于立体呈现 | 开发板实测 |
| 同一次 `pfnPresent1` 里调两次 `pfnPresentCb` | 2.6 接口下第 0 个面的回调成功，第二次 `pfnPresentCb` 每次返回 `E_INVALIDARG`（`0x80070057`）；两次回调的字段只有 `hSrcAllocation` 不同，失败的面有线性的 `A8_UNORM`，也有 AFBC 的 `B8G8R8A8`。LogonUI 收到这个码后销毁设备并重建，开机停在登录界面，关机挂住 | 开发板实测 |
| `pfnPresent1` 的入参 | 面数组与个数、脏矩形数组与个数；目的、`pDXGIContext`、标志与翻页间隔整个调用只有一份。交帧回调 `DXGIDDICB_PRESENT` 只有一个 `hSrcAllocation`，没有脏矩形字段 | `[SDK: um/dxgiddi.h:507-528、:834-860]` |
| 微软样例驱动对多个面的处理 | render-only 样例驱动对每个面调一次 `pfnPresentCb`，`pDXGIContext` 相同，某面失败即返回该码；不处理脏矩形。它只报 WDDM 1.3 接口，那一档的 `pDXGIContext` 是 `D3DKMT_PRESENT` 的地址，不是 2.6 接口下的序号 | `[参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:88、:819-882]` |
| 交帧回调的 `pDXGIContext` | 头文件写作不透明值，驱动原样交给交帧回调；目的分配为 0 时目的由运行时与内核定 | `[SDK: um/dxgiddi.h:91、:514、:837-838]` |
| 窗口句柄的位置 | 驱动把 `pDXGIContext` 当内核呈现结构读 `hWindow`，这不是文档写法 | [推断]、`DxgiFns.cpp` 的 `PresentContextWindow` |
| 虚拟显示器设备启用时 DXGI 多一个适配器 | `EnumAdapters1` 多出虚拟显示器的适配器，排在 GPU 之后。描述与 GPU 相同（`RK3588 Mali-G610 GPU (WDDM render-only)`），LUID 是虚拟显示器适配器的（D3DKMT 枚举里它是 `RK3588 Virtual Monitor`、`render=0 indirect=1`）。在它上面建的设备照样落在 GPU 内核驱动上 | 开发板实测、[推断] |
| 交换链的设备不在 dwm 合成用的适配器上 | dwm 为这条交换链另建一个设备，在它上面打开应用缓冲，每帧 `CopySubresourceRegion` 拷进 STAGING 再读（跨适配器拷贝）。窗口关掉时这个设备随之销毁。交换链建在 GPU 适配器上时，dwm 在自己常驻的设备上直接打开应用缓冲，不拷 | 开发板实测 |

- 三种交换链的缓冲标志互不相同，因此驱动按缓冲标志区分，不按 `Flags` 与窗口区分（开发板实测）。
- 11.1 接口（1.2 表）下 dwm 的 Blt 帧走 GDI 读回时取不到窗口，驱动回 `S_OK`，画面正常（开发板实测）。2.6 接口（1.6.1 表）下同样的处理让任务栏与新窗口不上屏（开发板实测），因此不透明上下文的共享面帧改交回调，见 [design.md](design.md)的"共享面的帧交给运行时"。

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 适配器只渲染 | 板上枚举到的适配器是 `WDDM render-only`，没有可翻的显示，见 [D3D 运行时 › 呈现与交换链的 DDI 规则](../../../external/d3d-runtime/present-ddi.md) | 开发板实测 |
| Flip 类呈现不写 DMA | 内核驱动对 Flip 类呈现返回成功、不写命令，帧由 IDD 经用户态驱动读回取走 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 分配句柄的来源 | 交换链缓冲经 `pfnAllocateCb` 建分配，驱动拿得到 KMT 分配句柄；显存与导入的实现见 [kmod Windows 后端](../../../umd-common/kmod-win/device-memory/README.md) | `Resource.cpp` 的 `CreateSharedResource` |
| 渲染上下文的句柄 | panfrost 把运行时建的上下文句柄留在提交组上，前端按 `pipe_context` 取 | `pan_context.c` 的 `panfrost_wddm_context_runtime_hcontext` |
