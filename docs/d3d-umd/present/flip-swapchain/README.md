---
id: D3D-PRES-FLIP
title: flip 与合成交换链
paths:
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Rotate.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/RotateIdentity.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
---
# flip 与合成交换链

本模块把 dwm 交来的 Flip 帧、flip 模型与合成交换链的帧交给运行时，并在交换链轮换时只交换缓冲身份。

## 职责

- 负责：把 Flip 帧的源资源 KMT 分配句柄与渲染上下文交给 `pfnPresentCb`，目的由内核定（`DxgiFns.cpp` 的 `PresentCbSubmit`，Flip 路）。
- 负责：按后备缓冲的标志认出 hwnd flip 模型与合成交换链，同样交 `pfnPresentCb`（`PresentCbSubmit`，合成路）。
- 负责：`pDXGIContext` 不透明（1.4 起的表）时，共享面的 Blt 帧同样交 `pfnPresentCb`，窗口与合成由运行时与 dwm 负责。
- 负责：交换链轮换时在槽之间交换 `pipe_resource` 与 KMT 分配句柄，视图与已绑定状态跟着重指（`Rotate.cpp`）；退回拷贝式时任一端是 AFBC 时改用 GPU blit。
- 负责：交不出去时的最后处理：有窗口退 GDI 读回，没窗口时共享面回 `S_OK`、其余回 `DXGI_DDI_ERR_UNSUPPORTED`。
- 不负责：窗口 BitBlt 交换链的读回、`_Blt` 与目的资源拷贝，见 [blit 交换链](../blt-swapchain/README.md)。
- 不负责：主表面与切换显示模式，见 [主表面与切换显示模式](../primary-mode/README.md)。
- 不负责：共享分配的建立、打开与 CPU 访问前的屏障，见[跨进程共享资源](../../resources/shared-resources/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 呈现路线与交帧 | `D3D-PRES-FLIP-ROUTE` | 判路线，按路线把 Flip 帧或合成帧交给运行时 | `UmdPolicy.h` 的 `DecidePresentRoute`、`PresentRouteName`；`DxgiFns.cpp` 的 `_Present`、`PresentCbSubmit` |
| 缓冲身份轮换 | `D3D-PRES-FLIP-ROT` | 轮换前核对前提，按身份前移交换槽，退回拷贝式；拷贝式遇到 AFBC 改用 GPU blit | `Rotate.cpp`、`Rotate.h`、`RotateIdentity.h`；`DxgiFns.cpp` 的 `_RotateResourceIdentities` 与 `RotateByCopy` |

## 交换链与 dwm 的帧各走哪条路

| 交换链 | 路线 | 判定依据 |
|---|---|---|
| hwnd BitBlt（DISCARD） | 缺省采用 GPU 交帧或 GDI 读回，见 [blit 交换链](../blt-swapchain/README.md) | 源 `MiscFlags=0x8`、`BindFlags=0xa0`，不共享（开发板实测） |
| hwnd flip 模型（SEQUENTIAL / DISCARD） | 合成帧，交 `pfnPresentCb` | `Flags=0x1`、`hDst=0`，源 `0x20002 / 0xa8`（开发板实测） |
| 合成交换链（`CreateSwapChainForComposition`） | 合成帧，交 `pfnPresentCb` | 与 flip 模型同为 `Flags=0x1`、`hDst=0`，源 `0x20002 / 0xa8`，`pDXGIContext` 里没有窗口（开发板实测） |
| dwm 交 IDD 的帧 | Flip 帧，交 `pfnPresentCb` | `Flags=0x2`、`FlipInterval=1`、`hDst=0`，源 `MiscFlags=0x2`、`BindFlags=0xa8`（开发板实测） |
| dwm、开始菜单、LogonUI 与 DComp 表面的共享面 Blt 帧 | `pDXGIContext` 不透明（1.4 起的表）时交 `pfnPresentCb`；是地址（1.0～1.3 表）或为空时有窗口走 GDI 读回，没窗口回 `S_OK` | 源 `0x2 / 0xa8`，没有 `DISPLAYABLE_SURFACE`（开发板实测） |

- 前三种在 `Flags` 与 `hDst` 上分不开，靠后备缓冲的标志区分。每种交换链到驱动时的标志、缓冲标志与窗口有无见 [platform.md](platform.md)。
- 判定的次序与各条路线的条件见 [design.md](design.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 窗口 BitBlt 交换链的读回、`_Blt` 与 hDst 拷贝 | [blit 交换链](../blt-swapchain/README.md) |
| 主表面与切换显示模式 | [主表面与切换显示模式](../primary-mode/README.md) |
| 共享分配的建立、打开与 CPU 访问前的屏障 | [跨进程共享资源](../../resources/shared-resources/README.md) |
| 交帧前的同步诊断行 | [跨进程共享资源](../../resources/shared-resources/README.md) |
| 设备移除后向运行时上报 | [设备丢失](../../gallium/device-lost/README.md) |
| 提交与栅栏等待 | [提交与栅栏](../../gallium/flush-wait/README.md) |
| 帧到了之后 IDD 怎样取走 | [交换链处理](../../../virtual-display/driver/swapchain/README.md) |
| 合成后怎样上屏 | [flip 类 Present](../../../display/present/flip-present/README.md) |

## 依赖与被依赖

- 依赖：运行时的 `pfnPresentCb` 与 `pfnAllocateCb` 建的分配；panfrost 的 `pipe_resource` 与渲染上下文句柄；路线判定函数 `DecidePresentRoute`（`UmdPolicy.h`）。
- 被依赖：[资源与上传](../../resources/resources-upload/README.md)与[跨进程共享资源](../../resources/shared-resources/README.md)把呈现路线与交分配的事交给本模块；[多重采样与解析](../../pipeline/msaa/README.md)把交换链缓冲的身份轮换交给本模块。

## 代码位置

| 内容 | 位置 |
|---|---|
| `_Present` 的分流与最后处理 | `DxgiFns.cpp` 的 `_Present` |
| Flip 帧交帧 | 同文件的 `PresentCbSubmit`（`PRESENT_CB_PATH_FLIP`） |
| 合成帧交帧 | 同文件的 `PresentCbSubmit`（`PRESENT_CB_PATH_COMPOSE`） |
| 轮换入口与回退 | 同文件的 `_RotateResourceIdentities`；拷贝式回退 `RotateByCopy` |
| 轮换的前提、视图重指与销毁句柄改写 | `Rotate.cpp` 的 `RotateCheckSlots`、`RotateIdentitiesTry`、`RotateFollowRuntime`（拷贝式成功之后由 `DxgiFns.cpp` 的 `_RotateResourceIdentities` 调） |
| 身份前移与销毁句柄跟着运行时的轮换走 | `RotateIdentity.h` 的 `ShiftIdentities`、`FollowRuntimeRotation` |
| 路线判定与开关名 | `UmdPolicy.h` 的 `DecidePresentRoute`、`PresentRouteName` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| Edge 整窗空白，`Present` 行是 `path=gdi_readback` 加 `PresentMiss #n: no window, shared surface … -> S_OK` | 合成交换链的帧没交出去，dwm 收不到帧 | 看应用日志的 `path=`；看 dwm 日志有没有 `OpenResource` 打开应用的后备缓冲 | 去掉 `RK_UMD_NOCOMP` 与 `rk_umd_nocomp.txt`，改用合成路线 |
| `PresentMiss #n: … -> DXGI_DDI_ERR_UNSUPPORTED` 反复出现，画面停在上一帧 | 帧既没有窗口、源又不是共享面，或格式不是 GDI 能画的 32 位 | 看同一条 `Present` 行的 `src=`；看 `PresentGdiBlt` 的 `unsupported format` 行 | 应用改用 flip 模型或 BitBlt 模型；格式换 `B8G8R8A8` 或 `R8G8B8A8` |
| `PresentCb(comp) FAILED` 连续出现 | 交帧回调回了错，运行时不接受这一帧 | 看行里的 `hr`；看内核有没有对应的呈现失败日志 | 按 `hr` 查运行时；先放 `rk_umd_nocomp.txt` 退回 GDI 读回让窗口有画面 |
| 2.6 档下任务栏不出、新窗口不上屏，dwm 仍在响应；dwm 日志的 `Present #n:` 是 `path=gdi_readback src=0x2/0xa8`，后面跟 `PresentContext #n: … opaque runtime value with DXGI table 1.5` 与 `PresentMiss #n: no window, shared surface … -> S_OK` | 共享面的帧没交给运行时，dwm 收不到新内容；这是不认不透明上下文的旧路线 | 看 dwm 日志的 `path=`；换用本模块的驱动后同一帧应是 `path=shared_present_cb`，后面跟 `PresentCb(comp) ok` | 用带 `shared_present_cb` 的用户态驱动；临时放 `C:\rock5t\rk_umd_ddi111.txt` 退回 11.1 接口后重启 |
| `PresentMiss(shared) #n: … PresentCb failed -> return the PresentCb hr` | 不透明上下文的共享面帧交给运行时，回调回了错 | 看行里的 `hr` 与同一帧的 `PresentCb(comp) FAILED`；看内核在同一时刻有没有呈现失败日志 | 按 `hr` 查运行时与内核；临时放 `C:\rock5t\rk_umd_ddi111.txt` 退回 11.1 接口 |
| `PresentFlip #n: … falling back to gdi_readback` 每帧都出现 | Flip 帧条件不具备：没有交帧回调、源没有 KMT 分配句柄、子资源不是 0、取不到运行时上下文 | 看行里的原因与 `hAllocation` | 原因若是 `hAllocation=0x0`，说明该资源没走分配路径，查建资源时的 `CreateResource` 行 |
| `Rotate #n: path=copy-fallback reason="subresource still mapped"` | 轮换时有子资源还在映射中 | 看该应用是否在呈现前保持 Map | 应用侧改掉每帧 Map；这是应用行为，不是驱动缺陷 |
| `Rotate #n: path=copy-fallback reason="resource descriptions differ"` 或 `"mixed shared / non-shared resources"` | 交换链各缓冲的形态不一致，换身份会让视图对不上 | 看建资源时各缓冲的尺寸、格式、mip、采样数与标志 | 保持交换链缓冲同形；不一致时驱动只能用拷贝式，功能仍对 |
| `Rotate #n: path=copy-fallback reason="software screen"` | 软件档不轮换身份 | 看 `CreateDevice` 是不是软件档 | 正常现象，软件档保持改前行为 |
| `Rotate #n: create_sampler_view failed` 后画面错位 | 新身份上无法创建视图，本次轮换放弃 | 看这一行后面有没有 `path=copy-fallback` | 拷贝式回退会保证内容对；连续出现要查视图参数 |
| `ResourceDetachViews #n: resource … destroyed with views still alive (DDI violation)` | 资源比引用它的视图先销毁，运行时的调用次序不对 | 看同一进程的 `DestroyResource` 与视图销毁次序 | 驱动摘空视图避免悬垂；这行是运行时的违约记录 |
| 虚拟显示器设备启用时，翻页模型窗口的客户区整块黑、屏上取点 `0,0,0`，标题栏正常；dwm 日志成串出现 `D3DKMTLock2 failed (nt=0xC000000D, handle=…)` 与 `util_resource_copy_region: mapping src-texture failed` | 应用的设备建在虚拟显示器的适配器上，dwm 走跨适配器拷贝，每帧把应用缓冲拷进 STAGING 再读；这类缓冲不报 CpuVisible，CPU 拷贝映射不了，什么也没拷 | 看 dwm 日志每个窗口 `CopyDecision totals` 的 `staging=` 是否约涨 60；看内核日志窗口出现时 dwm 是否另建设备并在它上面打开应用缓冲（`open … flags 0x2`）；看应用选的适配器 LUID 是不是 `EnumAdapters1` 的第二个 RK3588 项 | CPU 映射不了的分配带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，拷贝与映射由驱动经暂存资源完成，见[资源与上传 › CPU 映射不了的资源](../../resources/resources-upload/README.md#CPU%20映射不了的资源) |
| 应用 flip 窗口画面不动，`PresentCb(comp) ok` 照打 | dwm 没去取帧，或取到的是旧分配 | 看 dwm 日志有没有打开该尺寸的后备缓冲；看 `Rotate hAllocation` 前后是否在轮转 | 核对交换链缓冲是不是经分配路径建的（`hAllocation` 非 0） |

## 本目录的文件

- [design.md](design.md)：两个微模块的流程、并发与设计选择，以及没实现的部分。
- [reference.md](reference.md)：日志行、开关与计数器。
- [platform.md](platform.md)：D3D 运行时、dwm 与 Mali-G610 一侧的规则。
- [testing.md](testing.md)：单测、探针组与开发板验证记录。
