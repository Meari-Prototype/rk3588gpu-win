# flip 与合成交换链的日志与开关

本文件只列本模块的日志行与开关；日志的采样口径见文末。

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `Present #n:` | `hSurface`、`srcSub`、`hDst`、`dstSub`、`Flags`、`FlipInterval`、`pDXGIContext` 有无、`path`、源资源的 `MiscFlags` / `BindFlags` | 每交一个面一次：`_Present` 一次，`_Present1` 只交第 0 个面，也是一次。`_Present1` 自己的 `Present1` 四行见 [D3D11.1 接口的参考](../../loading/d3d11-1/reference.md) |
| `PresentCb ok\|FAILED #n:` | `hr`、`hRTDevice`、`hSrcAllocation`、`hDstAllocation`、`pDXGIContext`、`hContext`、`BroadcastContextCount`、`srcSub`、`FlipInterval` | Flip 帧交帧之后，成败各一个计数器 |
| `PresentCb(comp) ok\|FAILED #n:` | 同上，去掉目的分配，另加 `MiscFlags`、`BindFlags` | 合成帧与不透明上下文的共享面帧（`path=shared_present_cb`）交帧之后；两种帧共用计数，靠 `MiscFlags` 区分（`0x20002` 是合成帧，`0x2` 是共享面） |
| `PresentMiss(shared) #n: shared surface with an opaque pDXGIContext=%p (DXGI table %s): …` | `pDXGIContext` 取值、DXGI 表版本、结果（`PresentCb failed -> return the PresentCb hr` 或 `PresentCb not possible, the runtime gets no frame -> S_OK`）、`hr`、`MiscFlags`、`BindFlags` | 不透明上下文的共享面帧没交出去 |
| `PresentFlip #n:` | 不交帧的原因、`hSurface`、`hAllocation` | Flip 帧的条件不具备 |
| `PresentCompose #n:` | 不交帧的原因、`hSurface`、`hAllocation`、`MiscFlags` | 合成帧的条件不具备 |
| `PresentMiss #n:` | 交不出去时的交代、`hr`、`MiscFlags`、`BindFlags` | 合成帧或 Blt 帧最终没交出去 |
| `RotateResourceIdentities #n:` | `Resources` | 每次轮换调用 |
| `Rotate #n: path=identity` | `Resources`、两条路的总次数 | 身份轮换成功 |
| `Rotate #n: path=copy-fallback` | 同上，另加 `reason` | 退回拷贝式 |
| `Rotate hAllocation #k:` | 轮换前后各槽的分配句柄 | 前 4 次身份轮换 |
| `Rotate #n: create_sampler_view failed` | — | 新身份上无法创建视图，本次退回拷贝式 |
| `RotateDestroyHandle: after the rotation each allocation is destroyed through the runtime resource handle of the slot that holds it (…)` | 第一次轮换的槽 0、`hAllocation`、`hRTResource`、槽数 | 进程内第一次共享槽轮换成功改完销毁句柄 |
| `RotateDestroyHandle: copy rotation of <n> owned shared slot(s) (…)` | 槽 0、`hAllocation`、`hRTResource`、槽数 | 进程内第一次自有共享槽走拷贝式轮换 |
| `RotateDestroyHandle FAILED #n: slot i/n … (identity\|copy rotation)` | 没改成的槽的地址、`hAllocation`、`hRTResource`、哪种轮换 | 该槽持有的 BO 的销毁句柄没改成（不是带运行时资源句柄的自有导入，或句柄不属于本组），只写没改成的槽 |
| `RotateDestroyHandle FAILED #n: copy rotation of <n> slots (more than 16, pResources[0]=…)` | 槽数、第一个资源句柄 | 超过 16 个槽的拷贝式轮换，销毁句柄没跟着改 |
| `pan_wddm_kmod: runtime resource handle %p is released while allocation handle=0x… (bo %p, size 0x…) still names it as its destroy handle; the allocation is destroyed by its handle instead (#n)` | 句柄、分配句柄、BO、大小、序号 | 槽销毁时还有别的 BO 以本槽句柄为销毁句柄，改为按分配句柄表销毁；前 8 条全写，之后每 256 条一条 |
| `pan_wddm_kmod: device destroyed with <n> owned allocation(s) still named by a runtime resource handle (first allocation handle=0x…); they were never released by this driver` | 块数、首块分配句柄 | 设备拆除时还有自有 BO 从没放掉 |
| `D3DKMTDestroyAllocation2 failed (nt=…, handle=…, by runtime resource\|by allocation handle list, h_rt_resource=…)` | 状态码、分配句柄、销毁方式、句柄 | kmod 销毁分配失败（设备移除时不写） |
| `DestroyResource #n: shared resource %p hAllocation=… hRTResource=… still has <n> reference(s) after the flush` | 槽地址、`hAllocation`、`hRTResource`、`pipe_resource` 的引用数 | 共享资源销毁时还有别的持有者，分配晚于 `DestroyResource` 返回才放 |
| `ResourceDetachViews #n:` | 资源地址 | 资源先于视图销毁 |
| `nocomp switch: ON\|off` | 命中的是哪一路、开或关时各走哪条路 | 进程第一次需要时 |

- `Present`、`PresentCb*`、`PresentMiss`、`PresentMiss(shared)` 走统一采样：前 3 条全打，之后详细开关下每 60 条一条、缺省每 1024 条一条（`Debug.cpp`）。
- 轮换的 `path=` 行同样采样，行里的两条路总数是真计数。
- `Rotate hAllocation` 前 4 次全打；`RotateDestroyHandle FAILED` 前 8 次全打，之后每 256 次一条；`DestroyResource … still has` 按 `d3d10umd_log_slot` 限频。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `RK_UMD_NOCOMP` | 恰为 `1` 时开 | 关 | 每进程第一次遇到会走合成路线的帧时读一次 |
| `C:\rock5t\rk_umd_nocomp.txt` | 存在且不是目录时开 | 关 | 同上 |
| DLL 同目录的 `rk_umd_nocomp.txt` | 同上 | 关 | 同上 |

- 三路任一命中就开，次序是环境变量、固定路径、DLL 同目录（`DxgiFns.cpp`）。
- 开着的含义：合成帧回到回退路线，全部 Blt 帧走 GDI 读回、没窗口跳过并回 `S_OK`。
- dwm 的 Flip 帧不读这个开关。
- 改开关不用重装，重开应用即生效；dwm 改不了环境变量，要放文件再重启 dwm。
- Blt 帧的实验开关 `rk_umd_bltgpu_off.txt` 归 [blit 交换链](../blt-swapchain/reference.md)。
