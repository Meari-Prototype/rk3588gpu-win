# 直接翻转、叠加与呈现时长的开关与日志

本文件只列本模块的开关、日志行与返回码。判定次序与共用函数见 [design.md](design.md)。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| 环境变量 `RK_UMD_MPO` | 恰好 `0` = 关；其它 = 开 | 开 | 进程内第一次需要叠加回答时读一次 |
| `C:\rock5t\rk_umd_mpo_off.txt` | 存在且不是目录 = 关 | 不存在 | 同上 |
| DLL 同目录的 `rk_umd_mpo_off.txt` | 存在且不是目录 = 关 | 不存在 | 同上 |

- 次序：环境变量 → 固定路径 → DLL 同目录。任一处判关即关，先命中的写进日志。
- 读一次就记住，改文件要重开进程才生效。dwm 来自 winlogon，设不了环境变量，用文件关。
- 与 D3D11 一侧同一个开关、同一个读取函数（`DxgiFns.cpp` 的 `d3d10umd_mpo_enabled`，描述在 `MpoPresent.h` 的 `MPO_SWITCH`），两个前端各自在第一次需要时读一次，同一进程里读到的值相同。
- 内核另有一个多平面开关 `Mpo`，缺省 1。本开关开着、内核开关为 0 时，能力与核对按内核的答案转（1 个平面，只放行单平面）。
- 直接翻转询问与呈现时长不看这个开关；能力类型 47、49 在开关关时返回 `E_NOTIMPL`，叠加核对返回 `S_OK`、`Supported=FALSE`，叠加呈现返回 `E_NOTIMPL`。呈现时长的答案由内核按本源的链路能力给（Escape `0xC42`）。

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `D3D9Mpo caps #n: source=… kernel max_planes=… max_rgb=… max_yuv=… overlay_caps=0x… stretch=… shrink=… -> MaxPlanes=… NumCapabilityGroups=…` | 内核的六个出参、折出的平面数与组数 | 能力类型 47 回答成功时 |
| `D3D9Mpo caps rejected owner=d3d9 reason=… type=… DataSize=… [expected=…] [pData=…] [source=…] [kernel_call_ok=… max_planes=… max_rgb=… max_yuv=… nt=0x…] -> E_INVALIDARG\|E_NOTIMPL (miss #n)` | 原因（`pData is NULL`、`DataSize`、`pInfo is NULL`、`the overlay switch is off`、`the kernel overlay caps query failed`、`the kernel reports no overlay plane`），类型、`DataSize`、期望值、显示源、内核的答案与 `nt`；一次查询只能命中一条 | 类型 47 的每次拒绝，同一原因只写第一次 |
| `D3D9Mpo group caps #n: source=… GroupIndex=… kernel overlay_caps=0x… stretch=… shrink=… max_yuv=… -> NumPlanes=… MaxStretchFactor=… MaxShrinkFactor=… OverlayCaps=0x…` | 内核的能力位、倍率与 `MaxYUVPlanes`，这一组的四个字段（组的三个数值与换成 D3DDDI 的位后的能力位） | 能力类型 49 回答成功时 |
| `D3D9Mpo group caps rejected owner=d3d9 reason=… type=… source=… [GroupIndex=… groups=…] [kernel_call_ok=… max_planes=… nt=0x…] -> E_INVALIDARG\|E_NOTIMPL (miss #n)` | 原因（`pData is NULL`、`DataSize`、`pInfo is NULL`、`the overlay switch is off`、`GroupIndex is not below the capability group count`、`the kernel overlay caps query failed`、`the kernel reports no overlay plane`、`the kernel answers no capability group`）与相关取值 | 类型 49 的每次拒绝，同一原因只写第一次 |
| `D3D9Mpo direct flip #n: Supported=… reason=… app=[…] dwm=[…] Flags=0x…` | 答案、`pan_wddm_dflip_reason_name` 的原因串、两份快照的宽高、格式、行距、修饰符、级数、层数、采样数、目标、有没有分配、句柄是否非空，询问标志 | 每次直接翻转询问 |
| `D3D9Mpo check #n: source=… planes=… Supported=… kernel_supported=… FailingPlane=… TryAgain=… nt=0x… device=…` | 最终答案、内核的答案、第一个失败的平面、重试位、`nt`、设备 | 内核核对返回后 |
| `D3D9Mpo check rejected owner=d3d9 reason=… source=… planes=… plane=… hResource=… sub=… sub_count=… allocation=0x… flags=0x… ycbcr=0x… device=… -> Supported=FALSE (miss #n)` | 原因（`switch-off`、`plane-count`、`no-planes`、`no-resource`、`subresource-out-of-range`、`no-allocation`、`ycbcr-flags`，取不到内核回答时为原因串），平面号与相关取值 | 叠加核对的每次拒绝，同一原因只写第一次 |
| `D3D9Mpo present rejected owner=d3d9 reason=… source=… planes=… [plane=… layer=… hResource=… sub=… sub_count=… allocation=0x…] [device=… rt_device=… pipe=…] -> E_INVALIDARG\|E_NOTIMPL (miss #n)` | 原因（与核对同一组，另加 `pfnPresentMultiPlaneOverlayCb is NULL`、`no runtime hContext for the pipe context`），平面号、层号与相关取值 | 叠加呈现的每次拒绝，同一原因只写第一次 |
| `D3D9Mpo present cb ok\|FAILED #n: hr=0x… hRTDevice=… hContext=… AllocationInfoCount=… PresentPlaneCount=… VidPnSourceId=…` | 回调的 HRESULT、设备、上下文、交出的分配数、平面数、显示源 | 回调返回后 |
| `D3D9Mpo present #n: plane order differs from layer order, allocations handed over in plane-table order, hr=0x… PresentPlaneCount=… VidPnSourceId=…: [i] layer L enabled E allocation=0x… …` | 回调的 HRESULT、平面数、显示源；每个平面的下标、层号、是否开着、交出的分配句柄 | 回调返回后，平面表里有开着的平面层号不等于下标时；单独计数 |
| `D3D9Mpo present duration #n: source=… DesiredPresentDuration=… -> smaller=… larger=… reason=… nt=0x… status=0x… device=…` | 显示源、请求的时长、两个出参、原因串（内核的原因码名，或 `no wddm kmod device`、`escape send failed`、`escape refused`）、通道返回码与信封状态 | 每次呈现时长查询，采样口径同成功行 |
| `GetCaps: type=48 (D3DDDICAPS_GET_MULTIPLANE_OVERLAY_FILTER_RANGE) is reserved for system use size=… pData=… -> E_NOTIMPL` | 类型、`DataSize`、`pData` | 运行时查询类型 48 时，每进程一次 |
| `d3d9 flush label=D3D9 present multi-plane pre-flush flags=0x0` | 冲批的标签与标志 | 叠加呈现交回调之前，详细日志档 |
| `CheckDirectFlipSupport data=… app=… dwm=… flags=0x…`、`CheckMultiPlaneOverlaySupport data=… source=… planes=… pPlanes=…`、`PresentMultiPlaneOverlay data=… source=… planes=… pPlanes=… Flags=0x… FlipInterval=… Reserved=…`、`CheckPresentDurationSupport data=… source=… desired=…` | 入口的入参原值 | 设 `D3D10UMD_D3D9_TRACE=1` 时每次调用 |

- 成功行与拒绝行的区别：成功行走统一采样（前 3 条全打，之后详细模式每 60 条一条、缺省每 1024 条一条）；拒绝行按（入口，原因）只写第一次，之后只计数，行尾的 `miss #n` 是这一原因命中的次数。
- 类型 47、49 的拒绝行不用未知类型的记号位：它们有自己的原因槽，类型 48 与未知类型共用 `D3D9Adapter.cpp` 的类型记号位。
- `D3D9Mpo check` 的行里 `kernel_supported=0` 是内核拒绝，`nt=` 非 0 是内核调用本身失败或没调成；取不到内核回答时的拒绝行（`reason=` 后面是原因串）只在缺导出、适配器或 KMT 设备打不开时出现。`nt=` 非 0 时同一时刻另有一行 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… <短名> source=… planes=… kmt_hDevice=0x… plane0_hResource=0x…: <该看什么>`（`MpoKernel.cpp` 的 `MpoKernelCheck3`，D3D11 与 D3D9 共用；短名与提示句在 `MpoPresent.h` 的 `CheckNtName`／`CheckNtHint`）。

## 返回码

| 入口 | 条件 | 返回 |
|---|---|---|
| 三个入口 | `hDevice` 或 `data` 为空 | `E_INVALIDARG`（`0x80070057`） |
| 类型 47、49 | `pData` 为空、`DataSize` 不符、`pInfo` 为空、组号不小于组数 | `E_INVALIDARG` |
| 类型 47、49 | 开关关、内核查询失败、内核报 0 个平面 | `E_NOTIMPL`（`0x80004001`） |
| 类型 47、49 | 其余 | `S_OK`，出参写好 |
| 类型 48 | 任何输入 | `E_NOTIMPL`，写一行原因 |
| 直接翻转询问 | 设备已判丢失 | `D3DDDIERR_DEVICEREMOVED`（`0x88760870`） |
| 直接翻转询问 | 其余（含不支持直接翻转） | `S_OK`，`Supported` 写答案 |
| 叠加核对 | 设备已判丢失 | `D3DDDIERR_DEVICEREMOVED`，`Supported=FALSE` |
| 叠加核对 | 开关关、平面不合、内核拒绝、取不到内核回答 | `S_OK`，`Supported=FALSE` |
| 叠加呈现 | 设备已判丢失（含回调失败后查到整卡复位） | `D3DDDIERR_DEVICEREMOVED` |
| 叠加呈现 | 开关关、回调为空、上下文取不到 | `E_NOTIMPL` |
| 叠加呈现 | 平面表不合格 | `E_INVALIDARG` |
| 叠加呈现 | 回调返回 | 回调的 HRESULT 原样 |
| 呈现时长 | `data` 为空 | `E_INVALIDARG` |
| 呈现时长 | 其余 | `S_OK`，两个最接近值取自内核的回答；取不到时都写 0 |

- 设备入口的失败码会留成设备错误：下一次 `pfnPresent` 直接把这个码交给应用、不调驱动（见[窗口呈现](../windowed/README.md)的"应用的 Present 没到驱动"）。三个查询入口因此在正常输入上一律返回 `S_OK`，做不到的一项写进出参。
- 内核回的 `nt` 里，`0xc0000008` 是 `STATUS_INVALID_HANDLE`：内核不认识这次调用里的某个句柄（核对现建的 KMT 设备、按分配交的 `hResource` 都不是内核要的那个）。它不是平面属性不合，判据是同一时刻 `MpoKernel.cpp` 写的 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… …` 一行，含义与处理见 [README.md](README.md) 的排障表。
