# 跨进程共享资源的平台规则

本文件只写属于共享资源的系统与应用行为。几个模块共用的外部事实写在 `docs/external/`。

## D3D 运行时与 DXGI 的规则

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 两种句柄在 DDI 里没有区别 | 应用用旧式句柄或 NT 句柄 | 都换成已打开的分配，再调 `OpenResource` | 只按 `MiscFlags` 的 `SHARED` 位判，不分支 | `[SDK: um/d3d10umddi.h:372-407、:497-511]`；换算是运行时做的，未反汇编核对 `[推断]` |
| 分配先由运行时打开 | 调 `OpenResource` 之前 | 打开信息里是本进程的分配句柄 | 直接用，不自己开 | `[SDK: um/d3d10umddi.h:499-504]` |
| 资源级私有数据随建分配交上去 | `pfnAllocateCb` 带 `pPrivateDriverData` | 打开方在 `OpenResource.pPrivateDriverData` 收到同一份 | 不能假设它可信，要逐字段核 | `[SDK: um/d3d10umddi.h:509-510]`；开发板实测：打开方收到同一份私有数据 |
| 打开失败后不再调 `DestroyResource` | `OpenResource` 返回错误 | 运行时放弃这个资源 | 失败路径要自己清干净 | — |
| 销毁返回后回收资源句柄 | `DestroyResource` 返回 | 回收资源句柄、关打开侧的句柄 | 最后一次放要在返回前 | — |
| 跨进程交接像 keyed mutex | IDD 宿主取帧、dwm 交帧 | 把生产者的完成作为 GPU 等待排在消费端上下文上 | CPU 访问前自己排屏障 | 开发板实测：消费端上下文上排有生产者完成的 GPU 等待；电脑上未确认 `[推断]` |
| 驱动不实现 keyed mutex | 任何情况 | 前端那几个 `D3DKMT*KeyedMutex` 入口是空实现，返回 `STATUS_NOT_IMPLEMENTED` | 互斥由运行时与系统做 | — |
| NT 句柄是 11.1 的接口 | 应用要 NT 句柄 | `CreateSharedHandle` 与 `OpenSharedResource1` 在 11.1 的设备接口上 | 本驱动的接口版本缺省报 12 项（含 D3D11.1），功能等级缺省报 11_1。取 NT 句柄与打开这一层由运行时提供：开发板实测，在 10_0 设备上取 NT 句柄与打开都成功 | `[SDK: shared/dxgi1_2.h:777；um/d3d11_1.h:4756]`；接口版本见 `UmdPolicy.h` 的 `SupportedDDIVersions` |
| 带 `SHARED` 的缓冲收得 | 应用建 `D3D11_BUFFER_DESC`（`MISC_SHARED`）再 `GetSharedHandle`，另一进程 `OpenSharedResource` | 建成、取句柄、子进程打开三步全成功（WARP，`ExtendedResourceSharing=1`）。Microsoft Learn 的共享页只写二维纹理，缓冲属于运行时没承诺的地带 | 驱动不缓冲共享时按打开失败回错即可，探针只记答复不判对错 | 电脑上运行 `d3d11probe -warp -sharex`：`TEST sharex_buffer INFO create=0x0 handle=0x0 open=0x0` |
| "即使 ERS = 1 也不能共享"的四种在旧式句柄路径上不回错 | 深度模板、多重采样、可映射用法（STAGING）、`TEXTURECUBE` 加 `MISC_SHARED` | 建资源、`GetSharedHandle`、子进程打开三步全成功（WARP；`RESOURCE_CLAMP` 例外，建资源即回 `E_INVALIDARG`）。文档说这些不能共享，26100 的运行时没有在旧式句柄路径上拦 | 运行时拦不住的组合要驱动自己拦：驱动在 `CreateResource` 按同一张清单（`UmdPolicy.h` 的 `SharedRejectFor`）回 `E_INVALIDARG` 并写原因 | 电脑上运行 `d3d11probe -warp -sharex`：`TEST sharex_reject_ds/_msaa/_usage/_cube FAIL step=create hr=0x0 handle=0x0 open=0x0` |
| 11_0 以下不许二维纹理带 UAV 绑定 | 设备功能等级 10_0 / 10_1，应用建带 `BIND_UNORDERED_ACCESS` 的二维纹理 | 运行时在调驱动之前就回 `E_INVALIDARG`（`0x80070057`），驱动没收到建资源的请求 | 驱动不用改；探针在这一档把该项记 SKIP 并写明原因 | 开发板实测：ARM64 与 x64 都是 `step=create hr=0x80070057`；电脑上运行 `d3d11probe -warp -sharex -sharexfl 10_1`：`TEST sharex_uav SKIP device feature level is 10_1: CreateTexture2D with BIND_UNORDERED_ACCESS returns 0x80070057` |
| D3D11 共享纹理给别的 API 用的描述由运行时决定写不写 | 应用建带 `SHARED` 一类杂项标志的二维纹理 | 运行时私有数据（0x68 字节）的 +0x08～+0x14（宽、高、格式、数组长）只在 `CDevice::IsCrossApiShareableTexture2D` 为真时写，否则为 0，D3D9 打开时按这几项核对、回 `E_INVALIDARG`。为真要求单 mip、`DEFAULT`、无 CPU 访问、单采样、格式在 8 种常用颜色格式内，且绑定恰好是 `RENDER_TARGET \| SHADER_RESOURCE`；内核驱动版本不低于 WDDM 2.7 并在 `DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport` 声明可显示分配时，绑定放宽到 SRV、RT、UAV、解码、编码的任意子集 | 用户态驱动改变不了：描述在调 `CreateResource` 之前就写好，判定读的是应用的建资源参数与内核驱动的能力。本驱动的内核驱动不声明 `DisplayableSupport`，只带 `RENDER_TARGET` 的共享纹理在板上不能被 D3D9 打开；细节与板上对照行见 [D3D9 共享资源与显存让出](../../../d3d9/resources/shared-offer/README.md) | `[SDK: shared/d3dkmdt.h:2185-2199；shared/d3dkmddi.h:2478]`；电脑上 x64 `d3d11.dll` 10.0.26100.9711 的公开符号反汇编与实机断点（NVIDIA，电脑实测） |
| 带 `SHARED` 的缓冲在本驱动没有跨进程打开路径 | 应用建 `D3D11_BUFFER_DESC`（`MISC_SHARED`）再 `GetSharedHandle`，另一进程 `OpenSharedResource` | 板上：建缓冲与取句柄两步都成功（`create=0x00000000 handle=0x00000000`），跨进程打开那一步没有发生——探针的子进程没有启动，`open=0x80004005` 是探针的占位值 | 驱动不为缓冲建自建共享分配（共享路线的形状判据只收二维纹理），`OpenResource` 照 `RKG_SURF_PRIV` 还原的模板是纹理的，对缓冲不适用；`CreateResource` 把共享缓冲退回设备分配并写一行对象、字段与取值 | 开发板实测：ARM64 与 x64 都是这一结果，该项前后没有 `child pid=` 行；`d3d11probe.c` 的 `spawn_child` 在子进程启动成功时输出这一行 |

- 开发板实测：NT 句柄一项通过，子进程用 10_0 设备打开同一个 NT 句柄，1000 次开 / 关都成功。
- 共享缓冲在本驱动的答复：创建方（`CreateResource`）不为缓冲建自建共享分配——共享路线的形状判据（`SharedAllocShapeOk`）只收二维纹理，缓冲退回设备分配；驱动在 `CreateResource` 写一行对象、字段与取值（`shared buffer has no cross-process open path in this driver: MiscFlags=… dim=… format=… bind=… mip=… array=… samples=… target=… -> device alloc`）。因此本驱动的代码路径上没有缓冲的跨进程打开路径：打开方的 `OpenResource` 照 `RKG_SURF_PRIV` 还原的是共享路线的纹理模板，缓冲没有这份私有数据。开发板实测：`sharex_buffer` 的 `create` 与 `handle` 两步成功，探针的诊断行是 `shared handle=0x0 spawn rc=-1`。TEST 行的 `handle=` 是 `GetSharedHandle` 的 HRESULT，诊断行的 `shared handle=` 是句柄值：`GetSharedHandle` 返回成功，但共享句柄为空。`d3d11probe.c` 的 `sx_run_buffer` 只在句柄非空时调用 `spawn_child`，`spawn rc=-1` 是初值，子进程没有启动，`open=0x80004005` 是探针的占位值。驱动的打开路径没有被调用。

## dwm 与应用的行为

| 事实 | 后果 | 依据 |
|---|---|---|
| dwm 建 / 毁 1920x1080 B8G8R8A8 共享面，`MiscFlags` 0x2、`BindFlags` 0xa8，两分钟约 5.1 万次 | 共享路径的日志必须限频 | 开发板实测 |
| 窗口应用的交换链后备缓冲 `MiscFlags` 0x8（`DISCARD_ON_PRESENT`）、`BindFlags` 0xa0，不带 `SHARED` | 它靠 `BIND_PRESENT` 经共享路线 | 开发板实测 |
| IDD 宿主每帧拷一帧，`CopyResource`、`Map`、`Unmap` 各约 534 次 | 拷贝与映射是热路径，屏障一帧只做一次 | 开发板实测 |
| dwm 交帧时 GPU 通常还差一个提交没完成 | 同步只能在消费端做，生产端不等 | 开发板实测 |
| 应用取句柄的两种写法：旧式经 `GetSharedHandle`，NT 经 `CreateSharedHandle` 并靠句柄继承传给子进程 | 探针按这两种写法测 | — |

## Mali-G610 的硬件事实

| 事实 | 后果 | 依据 |
|---|---|---|
| 线性布局的行距按 64 B 对齐（arch 7 及以上） | pitch 取 256 B 对齐满足它，不需要另算 | `[参考: src/panfrost/lib/pan_layout.h:175-200]` |
| 显式布局只支持单 mip、单 array、单采样 2D | 分流条件与它对齐，其余退回设备分配 | `[参考: src/panfrost/lib/pan_layout.c:85-92]` |
| 线性资源映射直接给 BO 的 CPU 指针，不经暂存副本 | 共享资源的映射没有额外复制 | — |
| 导入的 BO 在本进程 VM 里按自动地址映射 | 同一个分配在多个进程里各占一段地址 | — |
| 借来 BO 的地址随运行时关打开侧句柄回收，驱动不显式释放 | 驱动释放自己的地址会让未完成的访问落到未映射页 | — |

- 显存分配与 `Lock2`、`Unlock2` 的语义见[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）。
